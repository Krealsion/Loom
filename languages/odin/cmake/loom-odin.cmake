# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (c) 2026 Joshua DeMoss
#
# Building a weave written in Odin: `loom_odin_weave(<name> <package folder>)` compiles the Odin
# package in that folder into the shared library <name>.so (<name>.dll on Windows) in the including
# directory's `weaves/` folder, linked against Loom's C door, `loom::c`: the installed package's
# after `find_package(loom)`, or Loom's own inside Loom's build. On Windows the door's DLL is put
# beside every weave, where Loom's loader looks for what a weave needs. An Odin weave carries the
# Odin runtime and no C++ of its own: the door's is inside the door.
#
# Including this file sets LOOM_ODIN_FOUND: TRUE when an Odin compiler was found, LOOM_ODIN_COMPILER
# or `odin` on PATH (or in ODIN_ROOT), and FALSE otherwise, when the function is not defined.
# LOOM_ODIN_FLAGS are the compiler's own options for every weave (an optimization level, say).

if(NOT TARGET loom::c)
    message(FATAL_ERROR
        "loom-odin: there is no C door (loom::c). An Odin weave reaches Loom's core through it: "
        "find a Loom package that installs it, or build inside Loom.")
endif()
find_program(LOOM_ODIN_COMPILER NAMES odin HINTS ENV ODIN_ROOT)
if(NOT LOOM_ODIN_COMPILER)
    set(LOOM_ODIN_FOUND FALSE)
    return()
endif()
set(LOOM_ODIN_FOUND TRUE)
set(LOOM_ODIN_FLAGS "" CACHE STRING "Odin compiler options for every weave, words split on spaces")
# Odin links on Linux and macOS through `clang`. Where none is found, it links through the C
# compiler this build uses, which takes the same link line: Odin reads the driver it runs from
# ODIN_CLANG_PATH.
set(LOOM_ODIN_RUN "")
if(NOT WIN32)
    find_program(LOOM_ODIN_CLANG NAMES clang)
    if(NOT LOOM_ODIN_CLANG)
        set(LOOM_ODIN_RUN ${CMAKE_COMMAND} -E env "ODIN_CLANG_PATH=${CMAKE_C_COMPILER}")
    endif()
endif()
get_filename_component(_loom_odin_root "${LOOM_ODIN_COMPILER}" DIRECTORY)
set(LOOM_ODIN_PACKAGE "${CMAKE_CURRENT_LIST_DIR}/../loom")
file(GLOB LOOM_ODIN_PACKAGE_SOURCES CONFIGURE_DEPENDS "${LOOM_ODIN_PACKAGE}/*.odin")
set(LOOM_ODIN_WEAVES "${CMAKE_CURRENT_BINARY_DIR}/weaves")
file(MAKE_DIRECTORY "${LOOM_ODIN_WEAVES}")

# Inside Loom's build the door is a target of this build: a weave waits for it.
get_target_property(_loom_odin_door loom::c ALIASED_TARGET)

# What an Odin weave links. Odin links with the MSVC ABI's linker on Windows, which reads an import
# library: an MSVC Loom's door has one; a MinGW-w64 Loom's has a module definition beside its own,
# from which the linker Odin ships makes one.
set(LOOM_ODIN_IMPLIB "")
if(WIN32)
    if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
        set(LOOM_ODIN_LINK "-extra-linker-flags:/LIBPATH:$<TARGET_LINKER_FILE_DIR:loom::c>")
    else()
        set(LOOM_ODIN_IMPLIB "${CMAKE_CURRENT_BINARY_DIR}/door/loom-c.lib")
        add_custom_command(OUTPUT "${LOOM_ODIN_IMPLIB}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/door"
            COMMAND "${_loom_odin_root}/bin/lld-link.exe" /lib
                    "/def:$<TARGET_LINKER_FILE_DIR:loom::c>/loom-c.def" "/out:${LOOM_ODIN_IMPLIB}"
                    /machine:x64
            DEPENDS "$<TARGET_LINKER_FILE:loom::c>"
            COMMENT "The C door's import library, for Odin's linker"
            VERBATIM)
        add_custom_target(loom-odin-door DEPENDS "${LOOM_ODIN_IMPLIB}")
        set(LOOM_ODIN_LINK "-extra-linker-flags:/LIBPATH:${CMAKE_CURRENT_BINARY_DIR}/door")
    endif()
    set(LOOM_ODIN_SUFFIX ".dll")
else()
    # The door is found where it was built or installed, at build and at load.
    set(LOOM_ODIN_LINK
        "-extra-linker-flags:-L$<TARGET_LINKER_FILE_DIR:loom::c> -Wl,-rpath,$<TARGET_FILE_DIR:loom::c>")
    set(LOOM_ODIN_SUFFIX ".so")
endif()

function(loom_odin_weave name folder)
    get_filename_component(_src "${folder}" ABSOLUTE)
    file(GLOB _sources CONFIGURE_DEPENDS "${_src}/*.odin")
    set(_out "${LOOM_ODIN_WEAVES}/${name}${LOOM_ODIN_SUFFIX}")
    separate_arguments(_flags NATIVE_COMMAND "${LOOM_ODIN_FLAGS}")
    set(_beside "")
    if(WIN32)
        set(_beside COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:loom::c>
                            "${LOOM_ODIN_WEAVES}")
    endif()
    add_custom_command(OUTPUT "${_out}"
        COMMAND ${LOOM_ODIN_RUN} "${LOOM_ODIN_COMPILER}" build "${_src}" -build-mode:dll "-out:${_out}"
                ${_flags} "${LOOM_ODIN_LINK}"
        ${_beside}
        DEPENDS ${_sources} ${LOOM_ODIN_PACKAGE_SOURCES} "$<TARGET_LINKER_FILE:loom::c>"
        COMMENT "Odin weave ${name}"
        VERBATIM)
    add_custom_target(${name} ALL DEPENDS "${_out}")
    if(_loom_odin_door)
        add_dependencies(${name} ${_loom_odin_door})
    endif()
    if(TARGET loom-odin-door)
        add_dependencies(${name} loom-odin-door)
    endif()
    set_property(TARGET ${name} PROPERTY LOOM_ODIN_LIBRARY "${_out}")
endfunction()
