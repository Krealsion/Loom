# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (c) 2026 Joshua DeMoss
#
# The subdirectory witness's driver: configures tests/subdirectory in a tree of its own, with the
# outer build's generator, compiler and configuration, and builds its weave.
#   cmake -DZEN_LOOM_SOURCE=<repo> -DZEN_WORK=<tree> -DZEN_GENERATOR=<generator>
#         -DZEN_CXX_COMPILER=<compiler> -DZEN_CONFIG=<config> [-DZEN_CXX_FLAGS=...]
#         [-DZEN_ENV_INCLUDE=... -DZEN_ENV_LIB=... -DZEN_ENV_PATH=...]
#         -P tests/subdirectory/run.cmake

foreach(v ZEN_LOOM_SOURCE ZEN_WORK ZEN_GENERATOR ZEN_CXX_COMPILER ZEN_CONFIG)
    if(NOT DEFINED ${v} OR "${${v}}" STREQUAL "")
        message(FATAL_ERROR "subdirectory witness: -D${v}=... is required")
    endif()
endforeach()

# The toolchain's own environment, handed through. MSVC's cl.exe finds its headers and libraries
# through INCLUDE and LIB, and the linker its tools through PATH, which the shell that configured
# the outer tree had and the lane's fresh shell may not. tests/CMakeLists.txt captures them with
# `;` spelled `|`, so each stays one argument; empty where the toolchain needs none.
foreach(var IN ITEMS INCLUDE LIB PATH)
    if(DEFINED ZEN_ENV_${var} AND NOT ZEN_ENV_${var} STREQUAL "")
        string(REPLACE "|" ";" value "${ZEN_ENV_${var}}")
        set(ENV{${var}} "${value}")
    endif()
endforeach()

function(zen_run label)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "subdirectory witness: ${label} FAILED (exit ${rc})")
    endif()
    message(STATUS "subdirectory witness: ${label} ok")
endfunction()

# The outer build's flags when it has any; an empty value would replace the toolchain's defaults
# (MSVC's /EHsc among them) rather than keep them.
set(flags_args "")
if(DEFINED ZEN_CXX_FLAGS AND NOT ZEN_CXX_FLAGS STREQUAL "")
    set(flags_args "-DCMAKE_CXX_FLAGS=${ZEN_CXX_FLAGS}")
endif()

get_filename_component(here "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)
zen_run("configure" ${CMAKE_COMMAND} -S "${here}" -B "${ZEN_WORK}" -G "${ZEN_GENERATOR}"
        "-DCMAKE_CXX_COMPILER=${ZEN_CXX_COMPILER}"
        ${flags_args}
        "-DCMAKE_BUILD_TYPE=${ZEN_CONFIG}"
        "-DZEN_LOOM_SOURCE=${ZEN_LOOM_SOURCE}")
zen_run("build" ${CMAKE_COMMAND} --build "${ZEN_WORK}" --config "${ZEN_CONFIG}")
