# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (c) 2026 Joshua DeMoss
#
# Names the library a module definition is for: GNU ld's --output-def writes the C door's exports
# with no LIBRARY line, and an import library made from it would then name no DLL to load.
# cmake -DLOOM_DEF=<the .def> -DLOOM_DLL=<its DLL's file name> -P loom-c-def.cmake
file(READ "${LOOM_DEF}" _loom_def)
if(NOT _loom_def MATCHES "^LIBRARY")
    file(WRITE "${LOOM_DEF}" "LIBRARY \"${LOOM_DLL}\"\n${_loom_def}")
endif()
