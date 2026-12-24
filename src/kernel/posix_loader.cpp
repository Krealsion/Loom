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
#if defined(__linux__)
#include <link.h>
#include <sys/mman.h>
#endif

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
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

/// How many libraries the loader has loaded and unloaded so far in this process, whoever asked.
/// Both stay zero where the platform's loader does not say.
struct LoaderCounts {
    unsigned long long loaded = 0;
    unsigned long long unloaded = 0;
};

LoaderCounts loader_counts() {
    LoaderCounts counts;
#if defined(__linux__)
    // Every library is told the same two counts, so the first one's are enough.
    ::dl_iterate_phdr(
        [](dl_phdr_info* library, std::size_t, void* out) {
            *static_cast<LoaderCounts*>(out) = {library->dlpi_adds, library->dlpi_subs};
            return 1;
        },
        &counts);
#endif
    return counts;
}

/// An image opened by its own path: the path, the file seen there just before, how many times
/// the image has been handed out and not yet closed, and, once that is none, the loader's counts
/// when the image was last known to be the one recorded.
struct Opened {
    std::string path;
    FileSeen file;
    std::size_t times = 0;
    LoaderCounts last_known;
};

/// Every image opened by its own path that the loader still holds, process-wide and
/// single-threaded like the kernel it serves. An image all of whose opens here are closed stays
/// while the host's own share keeps it loaded: the file it came from is still the one recorded,
/// whoever holds it. The host closes that share unseen, and the loader may then give a later
/// image the same address, so such a record is asked about before it is believed
/// (`stands_for_path`). An image opened from a private copy is not among them, since no path
/// names the file it came from.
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

/// Whether the image at a record's address may, when the loader's counts were `then`, have been a
/// later one than the image recorded. A later image takes both an unload and a load since the
/// record was last known true. Where the loader does not count, it always may.
bool may_be_a_later_image(const Opened& record, const LoaderCounts& then) {
    return then.loaded == 0 || (then.loaded != record.last_known.loaded &&
                                then.unloaded != record.last_known.unloaded);
}

/// Drops each record whose image is gone, and carries each one that was surely true when the
/// loader's counts were `then` up to now. Called just before and just after this file's own
/// calls into the loader, which load and unload libraries as the host does: a record true before
/// the call is true after it while its image is there, and one in doubt stays in doubt.
void keep_records(const LoaderCounts& then) {
    for (auto at = opened().begin(); at != opened().end();) {
        Opened& record = at->second;
        if (record.times == 0 && held_under(record.path) != at->first) {
            at = opened().erase(at);
            continue;
        }
        if (record.times == 0 && !may_be_a_later_image(record, then)) {
            record.last_known = loader_counts();
        }
        ++at;
    }
}

#if defined(__linux__)
/// The device and number of the file mapped at `address`, as this process's table of mappings
/// spells them, or nothing where the table cannot be read or no file is mapped there.
std::string file_mapped_at(const void* address) {
    const auto wanted = reinterpret_cast<std::uintptr_t>(address);
    std::ifstream table("/proc/self/maps");
    for (std::string line; std::getline(table, line);) {
        std::istringstream words(line);
        std::uintptr_t first = 0;
        std::uintptr_t past = 0;
        char dash = 0;
        std::string access;
        std::string offset;
        std::string device;
        std::string number;
        words >> std::hex >> first >> dash >> past >> access >> offset >> device >> number;
        if (words && first <= wanted && wanted < past) {
            return (number == "0") ? std::string{} : device + " " + number;
        }
    }
    return {};
}
#endif

/// Whether `image` is mapped from the very file at `path` now, or nothing where the platform
/// does not say. A mapped file keeps its number, so no other file has it. The file at the path
/// is mapped for the asking, never run, and both answers are read from the one table: some file
/// systems give a file one device there and another to stat.
std::optional<bool> mapped_from_file_at(void* image, const std::string& path) {
#if defined(__linux__)
    link_map* loaded = nullptr;
    if (::dlinfo(image, RTLD_DI_LINKMAP, &loaded) != 0 || loaded == nullptr) {
        return std::nullopt;
    }
    const int in = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (in < 0) {
        return std::nullopt;
    }
    void* const there = ::mmap(nullptr, 1, PROT_READ, MAP_PRIVATE, in, 0);
    ::close(in);
    if (there == MAP_FAILED) {
        return std::nullopt;
    }
    const std::string of_image = file_mapped_at(loaded->l_ld);
    const std::string of_path = file_mapped_at(there);
    ::munmap(there, 1);
    if (of_image.empty() || of_path.empty()) {
        return std::nullopt;
    }
    return of_image == of_path;
#else
    (void)image;
    (void)path;
    return std::nullopt;
#endif
}

/// Whether `held`, the image the loader holds under `path`, may be taken for the file seen there
/// `now`. An image with no record is the host's own, and may: the host counts on one image for
/// the path. A record found to be of an image since gone is dropped, and the one in its place is
/// the host's own.
bool stands_for_path(void* held, const std::string& path, const FileSeen& now) {
    const auto known = opened().find(held);
    if (known == opened().end()) {
        return true;
    }
    const Opened& record = known->second;
    if (record.times == 0) {
        if (held_under(record.path) != held) {
            opened().erase(known);
            return true;
        }
        if (may_be_a_later_image(record, loader_counts())) {
            const std::optional<bool> mapped = mapped_from_file_at(held, path);
            if (mapped == true) {
                // The host closed the image recorded and opened this one from the file there. A
                // file written over in place under a share that never closed reads the same, and
                // is taken the same way: that share already maps the new bytes.
                opened().erase(known);
                return true;
            }
            if (mapped == false) {
                return false;
            }
            // Nothing says which image this is. The record stands: at worst the file is opened
            // twice, where an image wrongly shared would run old code under an answer of ok.
        }
    }
    return record.file == now;
}

#if defined(__linux__)
/// How a library that ends before its own headers say it does is spoken of, or nothing when it
/// does not, or is no library at all, which the loader says in its own words. The loader maps
/// what the headers name and reads it without asking how long the file is, and a page past a
/// file's end is no error it can return: the process is ended by a signal. A file that a build
/// or a copy is still writing is met so.
std::string cut_short(const std::string& file) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    const auto size = static_cast<std::uintmax_t>(std::streamoff(in.tellg()));
    ElfW(Ehdr) head{};
    if (!in.seekg(0) || !in.read(reinterpret_cast<char*>(&head), sizeof head) ||
        std::memcmp(head.e_ident, ELFMAG, SELFMAG) != 0 ||
        head.e_phentsize != sizeof(ElfW(Phdr))) {
        return {};
    }
    std::uintmax_t end = head.e_phoff + std::uintmax_t{head.e_phnum} * sizeof(ElfW(Phdr));
    in.seekg(static_cast<std::streamoff>(head.e_phoff));
    ElfW(Phdr) part{};
    for (unsigned i = 0;
         i < head.e_phnum && in.read(reinterpret_cast<char*>(&part), sizeof part); ++i) {
        if (part.p_type == PT_LOAD) {
            end = std::max(end, std::uintmax_t{part.p_offset} + part.p_filesz);
        }
    }
    if (end <= size) {
        return {};
    }
    return file + ": the file ends after " + std::to_string(size) + " of the " +
           std::to_string(end) + " bytes its headers name; it is still being written, or was cut";
}
#endif

/// Opens `file` with the platform's loader, or returns nullptr with the loader's words in
/// `error`, or with this file's own where the loader would not live to say any.
void* open_image(const std::string& file, std::string& error) {
#if defined(__linux__)
    error = cut_short(file);
    if (!error.empty()) {
        return nullptr;
    }
#endif
    const LoaderCounts before = loader_counts();
    keep_records(before);
    ::dlerror();
    void* image = ::dlopen(file.c_str(), kOpen);
    if (image == nullptr) {
        const char* words = ::dlerror();
        error = (words != nullptr) ? words : "dlopen failed";
    }
    keep_records(before);
    return image;
}

void close_image(void* image) {
    const LoaderCounts before = loader_counts();
    keep_records(before);
    ::dlclose(image);
    keep_records(before);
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
    void* image = open_image(copy, error);
    if (image == nullptr) {
        // The loader's words name the copy, a file their reader never sees: they are about the
        // library it was copied from.
        for (std::size_t at = error.find(copy); at != std::string::npos;
             at = error.find(copy, at + path.size())) {
            error.replace(at, copy.size(), path);
        }
    }
    if (::unlink(copy.c_str()) != 0 && image != nullptr) {
        const int code = errno;
        close_image(image);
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
    if (names_a_file) {
        now = file_at(path);
        held = held_under(path);
        if (held != nullptr && (!now || !stands_for_path(held, path, *now))) {
            return open_from_copy(path, error);
        }
    }
    void* image = open_image(path, error);
    if (image == nullptr) {
        return nullptr;
    }
    const auto known = opened().find(image);
    if (!names_a_file) {
        // A bare name the loader resolved to an image opened here by its path is one more open
        // of that image. Any other image a bare name reaches is not recorded: no path names its
        // file.
        if (known != opened().end() && known->second.times > 0) {
            ++known->second.times;
        }
    } else if (known != opened().end() && image == held) {
        ++known->second.times;
    } else if (now) {
        // Loaded just now from the file there, or the host's own image taken for its path.
        // Whatever was recorded at this address was of an image since gone.
        opened().insert_or_assign(image, Opened{path, *now, 1, {}});
    } else {
        opened().erase(image);
    }
    return image;
}

void posix_close_library(void* image) {
    const auto known = opened().find(image);
    const bool last = known != opened().end() && known->second.times > 0 &&
                      --known->second.times == 0;
    if (last) {
        known->second.last_known = loader_counts();
    }
    // The record goes with the image. Where the host's own share keeps the image loaded, the
    // record stays, so a file written at its path since is still told from the one it came from.
    close_image(image);
}

} // namespace loom::detail

#endif
