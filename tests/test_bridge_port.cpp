// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#include <doctest.h>

#include <zen/bridge/channel.hpp>

#include <chrono>
#include <cstdint>
#include <string>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h> // recv/SOCKET for the accepted-connection case, before windows.h
#include <windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

// Who may listen on a bridge port, and when: one listener at a time, and the same port again as
// soon as its host is gone. The operating system decides both, by options that mean different
// things on Windows and on POSIX, so the cases ask it, in one process and across two.

using namespace loom;

namespace {

/// A second process listening on a bridge port: the demo host, zen-bridge-host, started with every
/// handle this process lets a child inherit, and killed when this goes.
class OtherHost {
public:
    explicit OtherHost(std::uint16_t port) {
        const std::string host = ZEN_TEST_BRIDGE_HOST;
        const std::string wanted = std::to_string(port);
#ifdef _WIN32
        SECURITY_ATTRIBUTES inherited{sizeof(inherited), nullptr, TRUE};
        HANDLE write = nullptr;
        REQUIRE(CreatePipe(&said_, &write, &inherited, 0));
        REQUIRE(SetHandleInformation(said_, HANDLE_FLAG_INHERIT, 0));
        STARTUPINFOA start{};
        start.cb = sizeof(start);
        start.dwFlags = STARTF_USESTDHANDLES;
        start.hStdOutput = write;
        start.hStdError = write;
        std::string line = "\"" + host + "\" " + wanted;
        PROCESS_INFORMATION made{};
        const BOOL started = CreateProcessA(host.c_str(), line.data(), nullptr, nullptr, TRUE, 0,
                                            nullptr, nullptr, &start, &made);
        CloseHandle(write);
        REQUIRE(started);
        CloseHandle(made.hThread);
        process_ = made.hProcess;
#else
        int ends[2] = {-1, -1};
        REQUIRE(::pipe(ends) == 0);
        said_ = ends[0];
        process_ = ::fork();
        REQUIRE(process_ >= 0);
        if (process_ == 0) {
            ::dup2(ends[1], STDOUT_FILENO);
            ::dup2(ends[1], STDERR_FILENO);
            ::close(ends[0]);
            ::close(ends[1]);
            ::execl(host.c_str(), host.c_str(), wanted.c_str(), static_cast<char*>(nullptr));
            ::_exit(127);
        }
        ::close(ends[1]);
#endif
        // Its first line says which it is: listening, and where, or refused, and why.
        char c = 0;
        while (read_one(&c) && c != '\n') {
            first_line_ += c;
        }
    }

    ~OtherHost() {
        kill();
#ifdef _WIN32
        CloseHandle(said_);
#else
        ::close(said_);
#endif
    }

    OtherHost(const OtherHost&) = delete;
    OtherHost& operator=(const OtherHost&) = delete;

    const std::string& first_line() const { return first_line_; }

    /// The port it says it listens on, or 0 when it was refused one.
    std::uint16_t port() const {
        const std::string before = "listening on 127.0.0.1:";
        const std::size_t at = first_line_.find(before);
        return at == std::string::npos
                   ? std::uint16_t{0}
                   : static_cast<std::uint16_t>(std::stoi(first_line_.substr(at + before.size())));
    }

    /// End it with no goodbye, as a crash does, and return once it is gone.
    void kill() {
#ifdef _WIN32
        if (process_ != nullptr) {
            TerminateProcess(process_, 1);
            WaitForSingleObject(process_, INFINITE);
            CloseHandle(process_);
            process_ = nullptr;
        }
#else
        if (process_ > 0) {
            ::kill(process_, SIGKILL);
            int status = 0;
            ::waitpid(process_, &status, 0);
            process_ = -1;
        }
#endif
    }

private:
    bool read_one(char* c) {
#ifdef _WIN32
        DWORD n = 0;
        return ReadFile(said_, c, 1, &n, nullptr) && n == 1;
#else
        return ::read(said_, c, 1) == 1;
#endif
    }

#ifdef _WIN32
    HANDLE said_ = nullptr;
    HANDLE process_ = nullptr;
#else
    int said_ = -1;
    pid_t process_ = -1;
#endif
    std::string first_line_;
};

socket_t listen_on(std::uint16_t port) {
    std::string err;
    const socket_t listener = bridge_listen_tcp(port, &err);
    REQUIRE_MESSAGE(listener != kInvalidSocket, err);
    return listener;
}

socket_t connect_to(std::uint16_t port) {
    std::string err;
    const socket_t guest = bridge_connect_tcp("127.0.0.1", port, &err);
    REQUIRE_MESSAGE(guest != kInvalidSocket, err);
    return guest;
}

socket_t accept_from(socket_t listener) {
    std::string err;
    for (int i = 0; i < 5000; ++i) {
        bool would_block = false;
        const socket_t accepted = bridge_accept(listener, &would_block, &err);
        if (accepted != kInvalidSocket) {
            return accepted;
        }
        REQUIRE_MESSAGE(would_block, err);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    FAIL("no connection arrived");
    return kInvalidSocket;
}

/// Ask for a port something else listens on: refused, and on Windows in words that say why.
void check_refused(std::uint16_t port) {
    std::string err;
    const socket_t second = bridge_listen_tcp(port, &err);
    CHECK(second == kInvalidSocket);
    CHECK_FALSE(err.empty());
#ifdef _WIN32
    CHECK(err == "the port is already in use");
#endif
    bridge_close(second);
}

} // namespace

TEST_SUITE("bridge") {

TEST_CASE("port: a second listener on a port this process listens on is refused") {
    const socket_t first = listen_on(0);
    check_refused(bridge_socket_port(first));
    bridge_close(first);
}

TEST_CASE("port: a port another process listens on is refused here") {
    const OtherHost other(0);
    REQUIRE_MESSAGE(other.port() != 0, other.first_line());
    check_refused(other.port());
}

TEST_CASE("port: a port this process listens on is refused to another process") {
    const socket_t mine = listen_on(0);
    const OtherHost other(bridge_socket_port(mine));
    CHECK_MESSAGE(other.port() == 0, other.first_line());
    CHECK(other.first_line().find("failed: ") != std::string::npos);
    bridge_close(mine);
}

// A host that restarts opens the port its last life closed a moment ago. Closing the accepted side
// first is what leaves the ended connection in TIME_WAIT on the host's port and not on the guest's.
TEST_CASE("port: a host opens its port again at once, over one connection just ended and one its "
          "guest still holds") {
    const socket_t first = listen_on(0);
    const std::uint16_t port = bridge_socket_port(first);
    const socket_t ended = connect_to(port);
    const socket_t ended_here = accept_from(first);
    const socket_t held = connect_to(port);
    const socket_t held_here = accept_from(first);
    bridge_close(ended_here);
    bridge_close(held_here);
    bridge_close(ended);
    bridge_close(first);

    const socket_t again = listen_on(port);
    const socket_t guest = connect_to(port);
    bridge_close(accept_from(again));
    bridge_close(guest);
    bridge_close(held);
    bridge_close(again);
}

TEST_CASE("port: a killed host's port opens again at once, its guest still connected") {
    OtherHost other(0);
    const std::uint16_t port = other.port();
    REQUIRE_MESSAGE(port != 0, other.first_line());
    const socket_t guest = connect_to(port);
    other.kill();
    bridge_close(listen_on(port));
    bridge_close(guest);
}

// The program inherits every handle it may, and lives on after the listener it was started beside
// is closed. Were the listener one of those handles, the port would stay taken as long as it lives.
TEST_CASE("port: a program a host started does not keep the host's port") {
    const socket_t first = listen_on(0);
    const std::uint16_t port = bridge_socket_port(first);
    const OtherHost started(0);
    REQUIRE_MESSAGE(started.port() != 0, started.first_line());
    bridge_close(first);
    bridge_close(listen_on(port));
}

// A host accepts a guest, then starts a child that inherits every handle it may. Were the accepted
// connection one of them, the child would keep it open after the host closed it, and the guest
// would not be told the host is gone. The guest's read returns end-of-stream only when no inherited
// copy of the accepted socket is left.
TEST_CASE("port: a program a host starts does not keep a connection the host has accepted") {
    const socket_t listener = listen_on(0);
    const std::uint16_t port = bridge_socket_port(listener);
    const socket_t guest = connect_to(port);
    const socket_t accepted = accept_from(listener);
    {
        // The child holds every inheritable handle for as long as it lives (OtherHost sleeps in
        // its own serve loop); it is started AFTER the accept, so it inherits the accepted socket
        // unless that socket refuses to be inherited.
        const OtherHost child(0);
        REQUIRE_MESSAGE(child.port() != 0, child.first_line());
        bridge_close(accepted);
        bridge_close(listener);
        // A short receive timeout, so a read returns when nothing comes rather than blocking: were
        // the accepted socket inherited by the child, no end-of-stream would ever arrive.
#ifdef _WIN32
        const DWORD timeout = 20;
        ::setsockopt(static_cast<SOCKET>(guest), SOL_SOCKET, SO_RCVTIMEO,
                     reinterpret_cast<const char*>(&timeout), sizeof timeout);
#else
        struct timeval timeout{0, 20000};
        ::setsockopt(guest, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
#endif
        // The guest's connection is fully closed, so its read is told end-of-stream (recv 0),
        // not left waiting on a copy the child holds.
        char byte = 0;
        bool eof = false;
        for (int i = 0; i < 100 && !eof; ++i) {
#ifdef _WIN32
            const int n = ::recv(static_cast<SOCKET>(guest), &byte, 1, 0);
#else
            const long n = ::recv(guest, &byte, 1, 0);
#endif
            if (n == 0) {
                eof = true; // the connection is fully closed: nobody holds the other end
            } else if (n < 0) {
                continue; // the receive timed out; try again until the bound
            } else {
                break; // a byte: nobody sent one, so this would be a fault of its own
            }
        }
        CHECK(eof);
    }
    bridge_close(guest);
}

} // TEST_SUITE("bridge")
