// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The portable bridge transport: BridgeChannel's framing (shared) + the per-platform raw socket I/O
// and the connect/listen/accept helpers. The framing mirrors the proven isolation Channel exactly;
// only recv/send/close/set-nonblocking and the socket setup differ between POSIX and Winsock.

#include <zen/bridge/channel.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#ifdef _WIN32
// WSAPoll needs Windows Vista+ (_WIN32_WINNT >= 0x0600); set a floor if the toolchain left it lower
// or unset, BEFORE winsock2.h so the declaration is visible. (MinGW's default varies by version.)
#if !defined(_WIN32_WINNT) || (_WIN32_WINNT < 0x0600)
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace loom {

namespace {

constexpr std::size_t kMaxBacklog = 64u * 1024u * 1024u; // a peer that won't drain is contained

// ---- the per-platform raw-I/O seam (the ONLY platform-specific behavior) -----------------------

#ifdef _WIN32

bool last_would_block() { return WSAGetLastError() == WSAEWOULDBLOCK; }
bool last_interrupted() { return false; } // Winsock has no EINTR

long raw_send(socket_t s, const char* p, std::size_t n) {
    const int chunk = n > 0x7FFFFFFFu ? 0x7FFFFFFF : static_cast<int>(n);
    return ::send(static_cast<SOCKET>(s), p, chunk, 0);
}
long raw_recv(socket_t s, char* p, std::size_t n) {
    const int chunk = n > 0x7FFFFFFFu ? 0x7FFFFFFF : static_cast<int>(n);
    return ::recv(static_cast<SOCKET>(s), p, chunk, 0);
}
void set_nonblocking(socket_t s) {
    u_long mode = 1;
    (void)::ioctlsocket(static_cast<SOCKET>(s), static_cast<long>(FIONBIO), &mode);
}
/// Windows makes a socket inheritable, and a child started with its parent's handles would keep a
/// listener open after its host is gone: the host, started again, would be refused its own port.
void set_cloexec(socket_t s) {
    (void)::SetHandleInformation(reinterpret_cast<HANDLE>(s), HANDLE_FLAG_INHERIT, 0);
}
SOCKET native(socket_t s) { return static_cast<SOCKET>(s); } // the native arg type for socket calls
/// Nothing to set: Windows opens a port again over ended connections by itself. SO_REUSEADDR must
/// never be set here, where it lets a second program listen on a port already in use, in silence,
/// and a guest then reaches either one. SO_EXCLUSIVEADDRUSE is documented to refuse a listener on
/// 127.0.0.1 no more than this does, and to keep its port taken while an accepted connection lives.
void allow_reopening_at_once(socket_t) {}
/// Why the bind that just failed was refused, for the person who chose the port.
const char* bind_refusal() {
    switch (WSAGetLastError()) {
    case WSAEADDRINUSE:
        return "the port is already in use";
    case WSAEACCES:
        return "the port is in use by a program that shares it with no other, or reserved by Windows";
    default:
        return "bind(127.0.0.1) failed";
    }
}

#else

bool last_would_block() { return errno == EAGAIN || errno == EWOULDBLOCK; }
bool last_interrupted() { return errno == EINTR; }

long raw_send(socket_t s, const char* p, std::size_t n) {
    return static_cast<long>(::send(s, p, n, MSG_NOSIGNAL)); // no SIGPIPE on a gone peer
}
long raw_recv(socket_t s, char* p, std::size_t n) {
    return static_cast<long>(::recv(s, p, n, 0));
}
void set_nonblocking(socket_t s) {
    const int flags = ::fcntl(s, F_GETFL, 0);
    if (flags >= 0) {
        (void)::fcntl(s, F_SETFL, flags | O_NONBLOCK);
    }
}
/// Defence in depth, not the boundary: Loom's own sockets should not walk into any child
/// anyone spawns, but the embedding host's descriptors are not Loom's to annotate, which is
/// what the isolation host's exec-boundary sweep is for. fcntl rather than SOCK_CLOEXEC keeps
/// this plain POSIX, and the window between create and flag is no race: Loom is single-threaded.
void set_cloexec(socket_t s) {
    const int flags = ::fcntl(s, F_GETFD, 0);
    if (flags >= 0) {
        (void)::fcntl(s, F_SETFD, flags | FD_CLOEXEC);
    }
}
int native(socket_t s) { return s; } // on POSIX a socket IS an int fd
/// Without SO_REUSEADDR a restarted host is refused its own port while a connection of its last
/// life is in TIME_WAIT. A port something listens on is refused with it all the same.
void allow_reopening_at_once(socket_t s) {
    int yes = 1;
    (void)::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
}
const char* bind_refusal() { return "bind(127.0.0.1) failed"; }

#endif

} // namespace

// ---- BridgeChannel (framing — platform-agnostic over the raw-I/O seam) -------------------------

BridgeChannel::BridgeChannel(socket_t sock) : fd_(sock) { set_nonblocking(fd_); }

BridgeChannel::~BridgeChannel() { bridge_close(fd_); }

void BridgeChannel::queue(BridgeOp op, std::string_view payload) {
    if (failed_) {
        return;
    }
    if (payload.size() > kMaxFrameLen) {
        failed_ = true;
        return;
    }
    put_u32(outbox_, static_cast<std::uint32_t>(payload.size()));
    put_u8(outbox_, static_cast<std::uint8_t>(op));
    outbox_.append(payload);
    if (outbox_.size() - out_pos_ > kMaxBacklog) {
        failed_ = true;
    }
}

void BridgeChannel::flush() {
    if (failed_ || fd_ == kInvalidSocket) {
        return;
    }
    while (out_pos_ < outbox_.size()) {
        const long n = raw_send(fd_, outbox_.data() + out_pos_, outbox_.size() - out_pos_);
        if (n > 0) {
            out_pos_ += static_cast<std::size_t>(n);
        } else if (n < 0 && last_would_block()) {
            break; // kernel buffer full; the rest stays queued for next flush
        } else if (n < 0 && last_interrupted()) {
            continue;
        } else {
            failed_ = true; // EPIPE / ECONNRESET / other: peer gone
            return;
        }
    }
    // Reclaim the prefix already handed to the kernel. Clearing only on a complete drain is not
    // enough: a peer that keeps up but never lets the socket run dry leaves a residue at every
    // flush, and the buffer would grow by the session's whole volume (kMaxBacklog counts only
    // the unsent part). Compacting once the sent prefix is at least the unsent remainder keeps
    // copying linear and live storage within twice the owed backlog. As src/isolation/channel.cpp.
    if (out_pos_ == outbox_.size()) {
        outbox_.clear();
        out_pos_ = 0;
    } else if (out_pos_ >= outbox_.size() - out_pos_) {
        outbox_.erase(0, out_pos_);
        out_pos_ = 0;
    }
}

void BridgeChannel::poll(std::vector<BridgeIncoming>& out) {
    if (failed_ || fd_ == kInvalidSocket) {
        return;
    }
    char buf[8192];
    for (;;) {
        const long n = raw_recv(fd_, buf, sizeof(buf));
        if (n > 0) {
            inbox_.append(buf, static_cast<std::size_t>(n));
            if (inbox_.size() > kMaxBacklog) {
                failed_ = true;
                return;
            }
        } else if (n == 0) {
            eof_ = true;
            break;
        } else if (last_would_block()) {
            break;
        } else if (last_interrupted()) {
            continue;
        } else {
            failed_ = true;
            return;
        }
    }

    std::size_t pos = 0;
    while (inbox_.size() - pos >= 5) {
        Cursor header(std::string_view(inbox_).substr(pos, 5));
        std::uint32_t len = 0;
        std::uint8_t op = 0;
        (void)header.u32(len);
        (void)header.u8(op);
        if (len > kMaxFrameLen) {
            failed_ = true;
            break;
        }
        if (inbox_.size() - pos < static_cast<std::size_t>(5) + len) {
            break; // frame not fully arrived yet
        }
        out.push_back(BridgeIncoming{static_cast<BridgeOp>(op), inbox_.substr(pos + 5, len)});
        pos += static_cast<std::size_t>(5) + len;
    }
    if (pos > 0) {
        inbox_.erase(0, pos);
    }
}

// ---- socket setup (POSIX + Winsock) ------------------------------------------------------------

bool bridge_net_init(std::string* err) {
#ifdef _WIN32
    WSADATA wsa{};
    const int rc = WSAStartup(MAKEWORD(2, 2), &wsa);
    if (rc != 0) {
        if (err != nullptr) {
            *err = "WSAStartup failed";
        }
        return false;
    }
#else
    (void)err;
#endif
    return true;
}

void bridge_close(socket_t sock) {
    if (sock == kInvalidSocket) {
        return;
    }
#ifdef _WIN32
    ::closesocket(static_cast<SOCKET>(sock));
#else
    ::close(sock);
#endif
}

void bridge_send_raw(socket_t sock, std::string_view bytes) {
    // Best-effort raw write (reuses the same platform send() as flush()); loops over partial/EAGAIN.
    // Test-only: the only path that can put a MALFORMED transport frame on the wire.
    if (sock == kInvalidSocket) {
        return;
    }
    std::size_t off = 0;
    while (off < bytes.size()) {
        const long n = raw_send(sock, bytes.data() + off, bytes.size() - off);
        if (n > 0) {
            off += static_cast<std::size_t>(n);
        } else if (n < 0 && (last_would_block() || last_interrupted())) {
            continue;
        } else {
            break; // peer gone / error: nothing more we can do in a test helper
        }
    }
}

namespace {

void set_err(std::string* err, const char* msg) {
    if (err != nullptr) {
        *err = msg;
    }
}

} // namespace

socket_t bridge_listen_tcp(std::uint16_t port, std::string* err) {
    if (!bridge_net_init(err)) {
        return kInvalidSocket;
    }
    const socket_t s = static_cast<socket_t>(::socket(AF_INET, SOCK_STREAM, 0));
    if (s == kInvalidSocket) {
        set_err(err, "socket(AF_INET) failed");
        return kInvalidSocket;
    }
    set_cloexec(s);
    allow_reopening_at_once(s);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // 127.0.0.1 — never expose the bridge off-host
    if (::bind(native(s), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        set_err(err, bind_refusal());
        bridge_close(s);
        return kInvalidSocket;
    }
    if (::listen(native(s), 16) != 0) {
        set_err(err, "listen failed");
        bridge_close(s);
        return kInvalidSocket;
    }
    set_nonblocking(s);
    return s;
}

std::uint16_t bridge_socket_port(socket_t listener) {
    sockaddr_in addr{};
#ifdef _WIN32
    int len = static_cast<int>(sizeof(addr));
#else
    socklen_t len = sizeof(addr);
#endif
    if (::getsockname(native(listener), reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
        return 0;
    }
    return ntohs(addr.sin_port);
}

socket_t bridge_connect_tcp(const std::string& host, std::uint16_t port, std::string* err) {
    if (!bridge_net_init(err)) {
        return kInvalidSocket;
    }
    const socket_t s = static_cast<socket_t>(::socket(AF_INET, SOCK_STREAM, 0));
    if (s == kInvalidSocket) {
        set_err(err, "socket(AF_INET) failed");
        return kInvalidSocket;
    }
    set_cloexec(s);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
        set_err(err, "inet_pton: bad host address");
        bridge_close(s);
        return kInvalidSocket;
    }
    // Blocking connect (a one-time client setup); BridgeChannel sets non-blocking afterwards.
    if (::connect(native(s), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        set_err(err, "connect failed (is the bridge listening on that 127.0.0.1 port?)");
        bridge_close(s);
        return kInvalidSocket;
    }
    return s;
}

socket_t bridge_connect_tcp_begin(const std::string& host, std::uint16_t port, std::string* err) {
    if (!bridge_net_init(err)) {
        return kInvalidSocket;
    }
    const socket_t s = static_cast<socket_t>(::socket(AF_INET, SOCK_STREAM, 0));
    if (s == kInvalidSocket) {
        set_err(err, "socket(AF_INET) failed");
        return kInvalidSocket;
    }
    set_cloexec(s);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
        set_err(err, "inet_pton: bad host address");
        bridge_close(s);
        return kInvalidSocket;
    }
    set_nonblocking(s);
    if (::connect(native(s), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
#ifdef _WIN32
        const bool under_way = WSAGetLastError() == WSAEWOULDBLOCK;
#else
        const bool under_way = errno == EINPROGRESS || errno == EINTR;
#endif
        if (!under_way) {
            set_err(err, "connect failed (is the bridge listening on that 127.0.0.1 port?)");
            bridge_close(s);
            return kInvalidSocket;
        }
    }
    return s;
}

ConnectProgress bridge_connect_tcp_progress(socket_t sock, std::string* err) {
    // Asked with no wait. Windows says a refused connect in the exception set, POSIX as a
    // writable socket whose SO_ERROR names it.
#ifdef _WIN32
    fd_set writable;
    fd_set failed;
    FD_ZERO(&writable);
    FD_ZERO(&failed);
    FD_SET(native(sock), &writable);
    FD_SET(native(sock), &failed);
    timeval none{0, 0};
    const int n = ::select(0, nullptr, &writable, &failed, &none);
    if (n < 0) {
        set_err(err, "select on a connecting socket failed");
        return ConnectProgress::Failed;
    }
    if (n == 0) {
        return ConnectProgress::Pending;
    }
    const bool refused = FD_ISSET(native(sock), &failed) != 0;
#else
    pollfd p{};
    p.fd = sock;
    p.events = POLLOUT;
    const int n = ::poll(&p, 1, 0);
    if (n < 0) {
        if (errno == EINTR) {
            return ConnectProgress::Pending;
        }
        set_err(err, "poll on a connecting socket failed");
        return ConnectProgress::Failed;
    }
    if (n == 0) {
        return ConnectProgress::Pending;
    }
    const bool refused = (p.revents & (POLLERR | POLLHUP)) != 0;
#endif
    int code = 0;
#ifdef _WIN32
    int len = static_cast<int>(sizeof(code));
    (void)::getsockopt(native(sock), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&code), &len);
#else
    socklen_t len = sizeof(code);
    (void)::getsockopt(sock, SOL_SOCKET, SO_ERROR, &code, &len);
#endif
    if (refused || code != 0) {
        set_err(err, "connect failed (is the bridge listening on that 127.0.0.1 port?)");
        return ConnectProgress::Failed;
    }
    return ConnectProgress::Connected;
}

#ifndef _WIN32

socket_t bridge_listen_unix(const std::string& path, std::string* err) {
    const socket_t s = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (s == kInvalidSocket) {
        set_err(err, "socket(AF_UNIX) failed");
        return kInvalidSocket;
    }
    set_cloexec(s);
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (path.size() + 1 > sizeof(addr.sun_path)) {
        set_err(err, "AF_UNIX path too long");
        bridge_close(s);
        return kInvalidSocket;
    }
    std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
    (void)::unlink(path.c_str()); // remove a stale socket file
    if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        set_err(err, "bind(AF_UNIX) failed");
        bridge_close(s);
        return kInvalidSocket;
    }
    if (::listen(s, 16) != 0) {
        set_err(err, "listen failed");
        bridge_close(s);
        return kInvalidSocket;
    }
    set_nonblocking(s);
    return s;
}

socket_t bridge_connect_unix(const std::string& path, std::string* err) {
    const socket_t s = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (s == kInvalidSocket) {
        set_err(err, "socket(AF_UNIX) failed");
        return kInvalidSocket;
    }
    set_cloexec(s);
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (path.size() + 1 > sizeof(addr.sun_path)) {
        set_err(err, "AF_UNIX path too long");
        bridge_close(s);
        return kInvalidSocket;
    }
    std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
    if (::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        set_err(err, "connect(AF_UNIX) failed");
        bridge_close(s);
        return kInvalidSocket;
    }
    return s;
}

#else // _WIN32: this build has AF_UNIX on POSIX only; on Windows the bridge runs over TCP.

socket_t bridge_listen_unix(const std::string&, std::string* err) {
    set_err(err, "AF_UNIX listen is POSIX-only in this build (on Windows, listen on loopback TCP)");
    return kInvalidSocket;
}
socket_t bridge_connect_unix(const std::string&, std::string* err) {
    set_err(err, "AF_UNIX connect is POSIX-only in this build (on Windows, connect over TCP)");
    return kInvalidSocket;
}

#endif

bool bridge_wait_readable(const std::vector<socket_t>& socks, int timeout_ms) {
    // poll/WSAPoll, not select: no FD_SETSIZE ceiling, so a reconnecting fd-hog cannot walk the
    // server into undefined behavior (greedy is in the threat tier). timeout is in milliseconds
    // directly (negative = indefinite) — poll's own contract, no timeval dance.
#ifdef _WIN32
    using poll_fd_t = WSAPOLLFD;
#else
    using poll_fd_t = struct pollfd;
#endif
    std::vector<poll_fd_t> fds;
    fds.reserve(socks.size());
    for (socket_t s : socks) {
        if (s == kInvalidSocket) {
            continue;
        }
        poll_fd_t p{};
        p.fd = native(s); // int on POSIX, SOCKET on Winsock — matches each pollfd.fd type
        p.events = POLLIN;
        p.revents = 0;
        fds.push_back(p);
    }
    if (fds.empty()) {
        return false; // nothing to wait on (WSAPoll rejects a zero-length set; the callers never do)
    }
#ifdef _WIN32
    const int n = ::WSAPoll(fds.data(), static_cast<ULONG>(fds.size()), timeout_ms);
#else
    const int n = ::poll(fds.data(), static_cast<nfds_t>(fds.size()), timeout_ms);
#endif
    return n > 0;
}

std::string bridge_peer_name(socket_t sock) {
    // Where the far end is, as text a person can read in an inventory. Best effort and never
    // trusted: a peer address is a fact about the socket, not an identity.
    sockaddr_storage ss{};
#ifdef _WIN32
    int len = static_cast<int>(sizeof(ss));
    if (::getpeername(static_cast<SOCKET>(sock), reinterpret_cast<sockaddr*>(&ss), &len) != 0) {
        return {};
    }
#else
    socklen_t len = static_cast<socklen_t>(sizeof(ss));
    if (::getpeername(sock, reinterpret_cast<sockaddr*>(&ss), &len) != 0) {
        return {};
    }
    if (ss.ss_family == AF_UNIX) {
        return "unix";
    }
#endif
    if (ss.ss_family == AF_INET) {
        const auto* in4 = reinterpret_cast<const sockaddr_in*>(&ss);
        char buf[INET_ADDRSTRLEN] = {};
        if (::inet_ntop(AF_INET, &in4->sin_addr, buf, sizeof(buf)) == nullptr) {
            return {};
        }
        return std::string(buf) + ":" + std::to_string(ntohs(in4->sin_port));
    }
    if (ss.ss_family == AF_INET6) {
        const auto* in6 = reinterpret_cast<const sockaddr_in6*>(&ss);
        char buf[INET6_ADDRSTRLEN] = {};
        if (::inet_ntop(AF_INET6, &in6->sin6_addr, buf, sizeof(buf)) == nullptr) {
            return {};
        }
        return "[" + std::string(buf) + "]:" + std::to_string(ntohs(in6->sin6_port));
    }
    return {};
}

socket_t bridge_accept(socket_t listener, bool* would_block, std::string* err) {
    if (would_block != nullptr) {
        *would_block = false;
    }
#ifdef _WIN32
    const SOCKET a = ::accept(static_cast<SOCKET>(listener), nullptr, nullptr);
    if (a == INVALID_SOCKET) {
        if (WSAGetLastError() == WSAEWOULDBLOCK) {
            if (would_block != nullptr) {
                *would_block = true;
            }
        } else {
            set_err(err, "accept failed");
        }
        return kInvalidSocket;
    }
    // As a connecting and a listening socket are (set_cloexec, #63): a child a host starts while
    // this connection is open must not keep it alive after the host has closed it. Windows makes
    // an accepted socket inheritable; the listener's own flag does not reach it.
    set_cloexec(static_cast<socket_t>(a));
    return static_cast<socket_t>(a);
#else
    const int a = ::accept(listener, nullptr, nullptr);
    if (a < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            if (would_block != nullptr) {
                *would_block = true;
            }
        } else if (errno != EINTR) {
            set_err(err, "accept failed");
        } else if (would_block != nullptr) {
            *would_block = true; // EINTR: treat as "nothing this round", retry next poll
        }
        return kInvalidSocket;
    }
    set_cloexec(a); // an accepted connection inherits nothing from the listener's flags
    return a;
#endif
}

} // namespace loom
