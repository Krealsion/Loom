// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#pragma once

#if !defined(_WIN32)

#include <string>

namespace loom::detail {

/// Opens the weave at `path` with the platform's loader, its symbols kept to itself, and returns
/// the image, or nullptr with `error` saying why.
///
/// An image still open here is never taken for a file written at its path since. The loader hands
/// back an image it already holds under a path, whatever file is there now; so a path whose held
/// image was opened here from another file than the one there now is opened from a private copy
/// written beside the library and removed once the image is mapped, so nothing is left beside
/// it. Where that copy cannot be made the open is refused, naming the library and why; so is one
/// whose copy could not be removed, which is named too.
///
/// An image the process holds by other means, a library the host linked or opened itself, is
/// the host's own: it is shared for its path as the loader shares it, and counts from then on as
/// opened here from the file there at that moment. It stops counting so once the image is gone:
/// a host that closed its share and opened the library again holds a new image, which is its own
/// in turn. Where the platform cannot say which of the two the host holds, the file at the path
/// is opened from a private copy if it has changed. A path with no folder in it names no file:
/// the loader searches for it, and is asked as it is.
///
/// On Linux a library that ends before its own headers say it does, as one still being written
/// does, is refused in words: the loader would read past its end, which ends the process.
void* posix_open_library(const std::string& path, std::string& error);

/// Closes an image `posix_open_library` returned, once for each time it returned it.
void posix_close_library(void* image);

} // namespace loom::detail

#endif
