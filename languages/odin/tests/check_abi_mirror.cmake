# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (c) 2026 Joshua DeMoss
#
# The `odin_abi_mirror` entry: the Odin package keeps a mirror of Loom's C ABI and C door by hand,
# and a mirror that drifted from the headers would misread every delivery it is handed. This runs
# both layout programs, the headers' (abi_layout.c) and the package's (abi_layout/abi_layout.odin),
# and refuses any line on which they differ, naming it: a version, a constant, a struct's size or
# a field's offset. Moving the ABI or the door moves the mirror in the same change.
# cmake -DZEN_C_LAYOUT=<program> -DZEN_ODIN_LAYOUT=<program> -P check_abi_mirror.cmake
cmake_minimum_required(VERSION 3.16)
foreach(program IN ITEMS ZEN_C_LAYOUT ZEN_ODIN_LAYOUT)
    execute_process(COMMAND "${${program}}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "odin_abi_mirror: ${${program}} failed (exit ${rc}):\n${err}")
    endif()
    string(REPLACE "\r" "" out "${out}")
    string(STRIP "${out}" out)
    string(REPLACE "\n" ";" ${program}_lines "${out}")
endforeach()
list(LENGTH ZEN_C_LAYOUT_lines c_count)
if(c_count LESS 50)
    message(FATAL_ERROR "odin_abi_mirror: the headers' layout says only ${c_count} lines")
endif()
set(differ "")
foreach(line IN LISTS ZEN_C_LAYOUT_lines)
    list(FIND ZEN_ODIN_LAYOUT_lines "${line}" at)
    if(at EQUAL -1)
        list(APPEND differ "the headers say '${line}', and the Odin mirror does not")
    endif()
endforeach()
foreach(line IN LISTS ZEN_ODIN_LAYOUT_lines)
    list(FIND ZEN_C_LAYOUT_lines "${line}" at)
    if(at EQUAL -1)
        list(APPEND differ "the Odin mirror says '${line}', and the headers do not")
    endif()
endforeach()
if(differ)
    list(JOIN differ "\n  " said)
    message(FATAL_ERROR "odin_abi_mirror: the Odin package's mirror differs from Loom's headers:\n  ${said}")
endif()
message(STATUS "odin_abi_mirror: PASSED -- ${c_count} lines, the headers' and the mirror's alike")
