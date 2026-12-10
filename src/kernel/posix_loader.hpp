// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#pragma once

#if !defined(_WIN32)

#include <string>

namespace loom::detail {

/// Opens the weave at `path` with the platform's loader, its symbols kept to itself, and returns
/// the image, or nullptr with `error` saying why.
///
/// The image is always the file at `path` as it is now. The loader hands back an image it already
/// holds under a path, whatever file is there since; so a path it holds, whose file is not known
/// to be the one that image was opened from, is opened from a private copy written beside the
/// library and removed once the image is mapped, so nothing is left beside it. Where that copy
/// cannot be made the open is refused, naming the library and why; so is one whose copy could not
/// be removed, which is named too. A path with no folder in it names no file: the loader
/// searches for it, and is asked as it is.
void* posix_open_library(const std::string& path, std::string& error);

/// Closes an image `posix_open_library` returned, once for each time it returned it.
void posix_close_library(void* image);

} // namespace loom::detail

#endif
