// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#ifndef ZEN_TESTS_HELD_STDERR_HPP
#define ZEN_TESTS_HELD_STDERR_HPP

// The host's standard error, held for a case that reads what was written to it: the `box`
// suite's, since a box's only voice of its own is a line there.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <share.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

/// The host's standard error, taken into a file of its own while it is held: the box's only voice
/// of its own is one line there (`[loom box] ...`), so this is where its log bound is seen.
class HeldStderr {
public:
    HeldStderr() {
        path_ = std::filesystem::temp_directory_path() /
                ("zen-box-stderr-" + std::to_string(pid()) + ".txt");
        std::fflush(stderr);
#if defined(_WIN32)
        int fd = -1;
        _sopen_s(&fd, path_.string().c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY,
                 _SH_DENYNO, _S_IREAD | _S_IWRITE);
        saved_ = _dup(2);
        _dup2(fd, 2);
        _close(fd);
#else
        const int fd = ::open(path_.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        saved_ = ::dup(2);
        ::dup2(fd, 2);
        ::close(fd);
#endif
    }
    HeldStderr(const HeldStderr&) = delete;
    HeldStderr& operator=(const HeldStderr&) = delete;
    ~HeldStderr() { release(); }

    /// Give standard error back, and what was written to it while it was held.
    std::string take() {
        release();
        std::ifstream in(path_, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        std::error_code ec;
        std::filesystem::remove(path_, ec);
        return text;
    }

private:
    static long pid() {
#if defined(_WIN32)
        return _getpid();
#else
        return static_cast<long>(::getpid());
#endif
    }
    void release() {
        if (saved_ < 0) {
            return;
        }
        std::fflush(stderr);
#if defined(_WIN32)
        _dup2(saved_, 2);
        _close(saved_);
#else
        ::dup2(saved_, 2);
        ::close(saved_);
#endif
        saved_ = -1;
    }

    std::filesystem::path path_;
    int saved_ = -1;
};

/// How many times `words` stands in `text`.
inline std::size_t count_of(const std::string& text, const std::string& words) {
    std::size_t n = 0;
    for (std::size_t at = text.find(words); at != std::string::npos;
         at = text.find(words, at + words.size())) {
        ++n;
    }
    return n;
}

#endif // ZEN_TESTS_HELD_STDERR_HPP
