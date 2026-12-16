// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#pragma once

#if defined(_WIN32)

#include <string>

namespace loom::detail {

/// Opens the weave at `path`, read in the program's code page as every narrow path is (UTF-8 in a
/// program that runs in the UTF-8 code page), resolved against the current folder. The libraries
/// it needs are looked for beside it, in the program's folder, in the system folder and in any
/// folder the host added; never in the current folder or on PATH (docs/reference/kernel.md).
/// Returns the module, or nullptr with `error` saying, in one line of UTF-8, why it was refused.
///
/// The module is always the file at `path` as it is now. Windows hands back a module it already
/// holds under a path, whatever file is there since, and a copy to load that file from could not
/// be removed while it is loaded; so a path whose held module was mapped from another file is
/// refused, and the file there loads from any other path.
void* windows_open_library(const std::string& path, std::string& error);

} // namespace loom::detail

#endif
