// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The POSIX kernel's loader: how a weave is opened, and how the file at a path is opened when the
// platform's loader already holds another image under that path.

#include "posix_loader.hpp"

#if !defined(_WIN32)

#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <string>

namespace loom::detail {

namespace {

// RTLD_LOCAL keeps the library's symbols (including its own copy of loom) out of the global
// namespace, so the host and the library never interpose.
constexpr int kOpen = RTLD_NOW | RTLD_LOCAL;

/// How many names are tried for a private copy. A name is taken only by a copy that a process
/// which ended mid-open left behind, so the first try is the rule.
constexpr int kCopyNames = 16;

/// What the file system says of the file a path names, each part of which moves when the file is
/// written again: a linker writes a rebuild as another file under the old name, and a copy over
/// the old file keeps the file and moves its size or its times.
struct FileSeen {
    dev_t device = 0;
    ino_t file = 0;
    off_t size = 0;
    std::int64_t written_ns = 0;
    std::int64_t changed_ns = 0;
    bool operator==(const FileSeen&) const = default;
};

std::int64_t nanoseconds(const timespec& t) {
    return static_cast<std::int64_t>(t.tv_sec) * 1000000000 + t.tv_nsec;
}

std::optional<FileSeen> file_at(const std::string& path) {
    struct stat st {};
    if (::stat(path.c_str(), &st) != 0) {
        return std::nullopt;
    }
#if defined(__APPLE__)
    return FileSeen{st.st_dev, st.st_ino, st.st_size, nanoseconds(st.st_mtimespec),
                    nanoseconds(st.st_ctimespec)};
#else
    return FileSeen{st.st_dev, st.st_ino, st.st_size, nanoseconds(st.st_mtim),
                    nanoseconds(st.st_ctim)};
#endif
}

/// An image opened by its own path: the path, the file seen there just before, and how many
/// times the image has been handed out and not yet closed.
struct Opened {
    std::string path;
    FileSeen file;
    std::size_t times = 0;
};

/// Every image opened by its own path that the loader still holds, process-wide and
/// single-threaded like the kernel it serves. An image all of whose opens here are closed stays
/// while the host's own share keeps it loaded: the file it came from is still the one recorded,
/// whoever holds it. An image opened from a private copy is not among them, since no path names
/// the file it came from.
std::map<void*, Opened>& opened() {
    static std::map<void*, Opened> images;
    return images;
}

/// The image the loader would hand back for `path` without opening the file there, or nullptr
/// when it holds none. The loader's own count of the image is left as it was.
void* held_under(const std::string& path) {
#if defined(RTLD_NOLOAD)
    void* image = ::dlopen(path.c_str(), kOpen | RTLD_NOLOAD);
    if (image != nullptr) {
        ::dlclose(image);
    }
    return image;
#else
    (void)path;
    return nullptr;
#endif
}

bool write_all(int out, const char* bytes, std::size_t size) {
    while (size > 0) {
        const ssize_t n = ::write(out, bytes, size);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        bytes += n;
        size -= static_cast<std::size_t>(n);
    }
    return true;
}

/// Copies the file at `path`, which has a folder in it, to a new file in that folder which only
/// this user reads, and returns the copy's name. The name opens with a dot and ends with this
/// process and a count, so no build writes its output there and no pattern for libraries takes
/// it. Returns nothing, with `why` naming the file that failed and the system's words, when the
/// copy cannot be made; nothing is left then.
std::string private_copy(const std::string& path, std::string& why) {
    const int in = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (in < 0) {
        why = path + ": " + std::strerror(errno);
        return {};
    }
    const std::size_t name = path.rfind('/') + 1;
    const std::string stem = path.substr(0, name) + "." + path.substr(name) + ".loom-" +
                             std::to_string(::getpid()) + "-";
    static unsigned long made = 0;
    std::string copy;
    int out = -1;
    for (int tries = 0; tries < kCopyNames && out < 0; ++tries) {
        copy = stem + std::to_string(++made);
        // Created, and refused where the name exists: a file or a link left under it is neither
        // written through nor taken for the copy.
        out = ::open(copy.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, S_IRUSR | S_IWUSR);
        if (out < 0 && errno != EEXIST) {
            break;
        }
    }
    if (out < 0) {
        why = copy + ": " + std::strerror(errno);
        ::close(in);
        return {};
    }
    std::array<char, 1 << 16> block{};
    const std::string* failed = nullptr;
    int code = 0;
    while (failed == nullptr) {
        const ssize_t n = ::read(in, block.data(), block.size());
        if (n == 0) {
            break;
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            failed = &path;
            code = errno;
        } else if (!write_all(out, block.data(), static_cast<std::size_t>(n))) {
            failed = &copy;
            code = errno;
        }
    }
    ::close(in);
    if (::close(out) != 0 && failed == nullptr) {
        failed = &copy;
        code = errno;
    }
    if (failed != nullptr) {
        why = *failed + ": " + std::strerror(code);
        ::unlink(copy.c_str());
        return {};
    }
    return copy;
}

/// What is recorded of `held`, the image the loader holds under a path, or nothing. A record
/// with no open of its own left is believed only while its own path still names this image: the
/// host's share may have closed since, and the loader gives a later image the same address.
Opened* recorded(void* held) {
    const auto known = opened().find(held);
    if (known == opened().end()) {
        return nullptr;
    }
    if (known->second.times == 0 && held_under(known->second.path) != held) {
        opened().erase(known);
        return nullptr;
    }
    return &known->second;
}

std::string loader_words() {
    const char* words = ::dlerror();
    return (words != nullptr) ? words : "dlopen failed";
}

/// Opens the file at `path` from a private copy, since the loader would hand back the image it
/// holds under the path itself. The copy is removed before this returns, whatever happened.
void* open_from_copy(const std::string& path, std::string& error) {
    std::string why;
    const std::string copy = private_copy(path, why);
    if (copy.empty()) {
        error = path + " is still loaded as it was first opened, so the file there now is opened "
                       "from a private copy beside it, and that copy could not be made (" +
                why + ")";
        return nullptr;
    }
    ::dlerror();
    void* image = ::dlopen(copy.c_str(), kOpen);
    if (image == nullptr) {
        // The loader's words name the copy, a file their reader never sees: they are about the
        // library it was copied from.
        error = loader_words();
        for (std::size_t at = error.find(copy); at != std::string::npos;
             at = error.find(copy, at + path.size())) {
            error.replace(at, copy.size(), path);
        }
    }
    if (::unlink(copy.c_str()) != 0 && image != nullptr) {
        const int code = errno;
        ::dlclose(image);
        image = nullptr;
        error = path + " is still loaded as it was first opened, so the file there now was opened "
                       "from a private copy beside it, and that copy could not be removed (" +
                copy + ": " + std::strerror(code) + ")";
    }
    return image;
}

} // namespace

void* posix_open_library(const std::string& path, std::string& error) {
    const bool names_a_file = path.find('/') != std::string::npos;
    std::optional<FileSeen> now;
    void* held = nullptr;
    Opened* known = nullptr;
    if (names_a_file) {
        now = file_at(path);
        held = held_under(path);
        if (held != nullptr) {
            // An image opened here stands for the path only while the file there is the one seen
            // at its open. An image with no record is the host's own, linked or opened by the
            // host itself: it is shared as the loader shares it, since the host counts on one
            // image for the path, and it is recorded below as opened here from the file there
            // now.
            known = recorded(held);
            if (!now || (known != nullptr && !(known->file == *now))) {
                return open_from_copy(path, error);
            }
        }
    }
    ::dlerror();
    void* image = ::dlopen(path.c_str(), kOpen);
    if (image == nullptr) {
        error = loader_words();
        return nullptr;
    }
    if (known != nullptr && image == held) {
        ++known->times;
    } else if (!names_a_file) {
        // A bare name the loader resolved to an image opened here by its path is one more open
        // of that image. Any other image a bare name reaches is not recorded: no path names its
        // file.
        const auto same = opened().find(image);
        if (same != opened().end() && same->second.times > 0) {
            ++same->second.times;
        }
    } else if (now) {
        // Loaded just now from the file there, or the host's own image taken for its path.
        // Whatever was recorded at this address was of an image since gone.
        opened().insert_or_assign(image, Opened{path, *now, 1});
    } else {
        opened().erase(image);
    }
    return image;
}

void posix_close_library(void* image) {
    const auto known = opened().find(image);
    const bool last = known != opened().end() && known->second.times > 0 &&
                      --known->second.times == 0;
    ::dlclose(image);
    // The record goes with the image. Where the host's own share keeps the image loaded, the
    // record stays, so a file written at its path since is still told from the one it came from.
    if (last && held_under(known->second.path) != image) {
        opened().erase(known);
    }
}

} // namespace loom::detail

#endif
