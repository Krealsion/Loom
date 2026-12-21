# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (c) 2026 Joshua DeMoss
#
# The installed-package witness: a standalone project, configured against an install prefix,
# that reaches Loom only through find_package(loom), since a build tree can satisfy a target the
# export set never published. What it must not contain is the point: no compile option, no
# /Zc:preprocessor, no include path into Loom, no CMAKE_CXX_STANDARD. If one becomes necessary
# the package has stopped carrying its requirements: fix Loom's exported targets, not this file.

# Driven by tests/package/run.cmake against a freshly installed prefix.

cmake_minimum_required(VERSION 3.16)
project(loom-package-witness LANGUAGES CXX)

find_package(loom REQUIRED)

# ---- 0. the programs the package names ---------------------------------------------
#
# A consumer's own tests find the installed host -- and, where it was built, the session
# tooling -- through the package's variables, never by knowing the install layout. The package
# checks each path as it sets it; this states what it said, and fails on a claim without its
# thing, or on the tooling claimed where no kernel could host its run manager.
if(NOT DEFINED LOOM_HOST_PROGRAM OR NOT EXISTS "${LOOM_HOST_PROGRAM}")
    message(FATAL_ERROR "package witness: the package names no installed host (LOOM_HOST_PROGRAM)")
endif()
if(NOT DEFINED LOOM_SESSION_TOOLS)
    message(FATAL_ERROR
        "package witness: the package does not say whether it carries the session tooling "
        "(LOOM_SESSION_TOOLS)")
endif()
if(LOOM_SESSION_TOOLS)
    if(NOT TARGET loom::kernel)
        message(FATAL_ERROR
            "package witness: the package claims the session tooling, and has no kernel to host "
            "its run manager")
    endif()
    if(NOT EXISTS "${LOOM_RUNS_ARTIFACT}" OR
       NOT EXISTS "${LOOM_SESSION_RUNTIME}/loom_session/__init__.py")
        message(FATAL_ERROR
            "package witness: the session tooling the package claims is not all there: "
            "'${LOOM_RUNS_ARTIFACT}', '${LOOM_SESSION_RUNTIME}/loom_session'")
    endif()
    message(STATUS "package witness: host ${LOOM_HOST_PROGRAM}; session tooling "
                   "${LOOM_RUNS_ARTIFACT}, runtime ${LOOM_SESSION_RUNTIME}")
else()
    message(STATUS "package witness: host ${LOOM_HOST_PROGRAM}; this install carries no "
                   "session tooling, and says so")
endif()

# ...and the host says the package's release number (the top-level CMakeLists.txt, "the release
# number"): X.Y.N for a package, or the series X.Y and that it is no package.
execute_process(COMMAND "${LOOM_HOST_PROGRAM}" --version RESULT_VARIABLE version_rc
                OUTPUT_VARIABLE version_said ERROR_VARIABLE version_said)
string(STRIP "${version_said}" version_said)
if(loom_VERSION MATCHES "^[0-9]+[.][0-9]+[.][0-9]+$")
    set(version_want "loom-host ${loom_VERSION}  (weave ABI v")
elseif(loom_VERSION MATCHES "^[0-9]+[.][0-9]+$")
    set(version_want "loom-host ${loom_VERSION}, a build that is no package  (weave ABI v")
else()
    message(FATAL_ERROR "package witness: the package's version '${loom_VERSION}' is neither a "
                        "release number X.Y.N nor a series X.Y")
endif()
string(FIND "${version_said}" "${version_want}" version_at)
if(NOT version_rc EQUAL 0 OR NOT version_at EQUAL 0)
    message(FATAL_ERROR "package witness: the package is ${loom_VERSION}, and `loom-host --version` "
                        "says (exit ${version_rc}): ${version_said}")
endif()
message(STATUS "package witness: the package and `loom-host --version` say ${loom_VERSION}")

# ---- 1. the public macro surface -------------------------------------------------
#
# Links loom::core ONLY. That is the narrowest claim: the shape macros must work for a
# consumer who never touches the bus, the kernel, or a weave.
add_executable(witness-macros macro_surface.cpp)
target_link_libraries(witness-macros PRIVATE loom::core)

# ---- 2. the terminal core, reached the way a second presentation reaches it -------
# Links loom::terminal and loom::switchboard and nothing else: no console, its tree or renderer,
# none of which is exported.
add_executable(witness-terminal stranger_terminal.cpp)
target_link_libraries(witness-terminal PRIVATE loom::terminal loom::switchboard loom::core)

# ---- 2b. the history pair, reached the way an application outside this repository reaches it --
# Links loom::history, loom::switchboard and loom::core and nothing else: the Recorder and the
# Logger are reachable, and no console, console tree or terminal is.
add_executable(witness-history stranger_history.cpp)
target_link_libraries(witness-history PRIVATE loom::history loom::switchboard loom::core)

# ---- 2c. the crossing, reached the way a linking host reaches it -------------------
# Links loom::bridge, loom::switchboard and loom::core and nothing else: no console and no remote
# console, neither of which is exported.
add_executable(witness-bridge stranger_bridge.cpp)
target_link_libraries(witness-bridge PRIVATE loom::bridge loom::switchboard loom::core)

# ---- 2d. the decode allowance, reached the way a consumer sizing its own data reaches it --
# Links loom::core only: the declaration and the decoder that spends it are both there.
add_executable(witness-decode stranger_decode.cpp)
target_link_libraries(witness-decode PRIVATE loom::core)

# ---- 2f. the C door, reached the way a program in another language reaches it -------------
# A program written in C and compiled as C99, linking loom::c and nothing else: the suite's own
# program (tests/c_door/from_c.c), here built from the package alone. On Windows the door's DLL is
# put beside it, where the loader looks first.
enable_language(C)
add_executable(witness-door ${CMAKE_CURRENT_SOURCE_DIR}/../c_door/from_c.c)
target_link_libraries(witness-door PRIVATE loom::c)
if(WIN32)
    add_custom_command(TARGET witness-door POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:loom::c>
                $<TARGET_FILE_DIR:witness-door>)
endif()

# ---- 2e. the deciding half, reached the way a second host reaches it ----------------------
# Links loom::host-policy, loom::switchboard and loom::core: the authority store, its warden and
# the `authority` command, and no console. Where the install has a kernel, the load half below adds
# loom::kernel and the weave it loads.
add_executable(witness-authority stranger_authority.cpp)
target_link_libraries(witness-authority PRIVATE loom::host-policy loom::switchboard loom::core)

if(NOT TARGET loom::kernel)
    # Honest, and not a skip-in-disguise: on a build of Loom with no kernel there is no
    # dynamic-weave path to witness, and saying so beats silently proving half of this.
    message(STATUS
        "package witness: loom::kernel is absent from this install -- the macro-surface "
        "witness is built, the dynamic-weave witness is DECLARED ABSENT. (On Windows the "
        "kernel is the opt-in LOOM_ENABLE_WINDOWS_KERNEL development/demo backend.)")
    return()
endif()

# ---- 2. a real loadable weave ----------------------------------------------------
add_library(witness-weave SHARED stranger_weave.cpp)
target_link_libraries(witness-weave PRIVATE loom::core loom::switchboard)

# The weave build contract, reached through the installed package exactly as a stranger
# reaches it. It is a DIFFERENT law from the preprocessor requirement above: this one is
# about a loadable image (its static lifetime on ELF/GNU, its own runtime on Windows) and
# is platform-specific; that one is about compiling Loom's public headers at all and is
# MSVC-specific. A consumer calls this one by hand; the other arrives on its own.
loom_weave_build_contract(witness-weave)

# The deciding half's load half: refused, decided, loaded on the retry, through the real Kernel.
target_link_libraries(witness-authority PRIVATE loom::kernel)
target_compile_definitions(witness-authority PRIVATE
    "ZEN_WITNESS_WEAVE=\"$<TARGET_FILE:witness-weave>\"")
add_dependencies(witness-authority witness-weave)

# ---- 3. the host that loads it through the REAL kernel ----------------------------
add_executable(witness-host stranger_host.cpp)
# loom::terminal joins the link line for the SELF-DESCRIPTION half of this witness: a
# stranger that learns a vocabulary by message, then generates a form and composes a
# message from it, reaches for the composer -- and the composer has to be reachable
# through find_package exactly as the kernel is. Nothing here adds a compile OPTION.
target_link_libraries(witness-host
    PRIVATE loom::kernel loom::switchboard loom::terminal loom::core)
target_compile_definitions(witness-host PRIVATE
    "ZEN_WITNESS_WEAVE=\"$<TARGET_FILE:witness-weave>\"")
add_dependencies(witness-host witness-weave)

# ---- 4. the same weave built as a WebAssembly module, where the package builds them -------
# A package whose kernel hosts modules carries loom_wasm_weave(); with a wasi-sdk named
# (LOOM_WASI_SDK, a toolchain like the compiler), the stranger's weave is built as a module from
# the installed core's sources alone and loaded by the same host, which reads its containment back.
if(COMMAND loom_wasm_weave)
    if(NOT LOOM_WASI_SDK)
        message(STATUS
            "package witness: this package builds WebAssembly modules and no wasi-sdk is named "
            "(LOOM_WASI_SDK), so the boxed half is DECLARED ABSENT")
        return()
    endif()
    set(witness_module "${CMAKE_CURRENT_BINARY_DIR}/witness-weave.wasm")
    loom_wasm_weave(witness-weave-wasm OUTPUT "${witness_module}" SOURCES stranger_weave.cpp)
    add_executable(witness-host-box stranger_host.cpp)
    target_link_libraries(witness-host-box
        PRIVATE loom::kernel loom::switchboard loom::terminal loom::core)
    target_compile_definitions(witness-host-box PRIVATE
        "ZEN_WITNESS_WEAVE=\"${witness_module}\"" ZEN_WITNESS_BOXED=1)
    add_dependencies(witness-host-box witness-weave-wasm)
elseif(LOOM_WASI_SDK)
    message(FATAL_ERROR
        "package witness: a wasi-sdk is named (LOOM_WASI_SDK) and this package defines no "
        "loom_wasm_weave(), so a weave cannot be built as a module against it. A package built "
        "with LOOM_ENABLE_WASM carries it beside loom-weave.cmake; one built without has no box "
        "to load a module into.")
endif()
