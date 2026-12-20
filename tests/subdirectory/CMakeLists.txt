# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (c) 2026 Joshua DeMoss
#
# The subdirectory witness (the `weave_contract_subdirectory` entry): a project that builds Loom's
# source inside its own with add_subdirectory, and one weave of its own through
# loom_weave_build_contract(). A function reads the variables of the directory that calls it, so
# the contract runs here with this directory's variables, never Loom's. What it must give the weave
# is what Loom's libraries were built with: on the MSVC ABI the runtime is fixed in each object, and
# the weave's objects and the Loom objects it links share one image (KERN-05). The configure step
# says so or fails; the build then links the weave with those libraries.
# Driven by tests/subdirectory/run.cmake.

cmake_minimum_required(VERSION 3.16)
project(loom-subdirectory-witness LANGUAGES CXX)

if(NOT DEFINED ZEN_LOOM_SOURCE OR NOT EXISTS "${ZEN_LOOM_SOURCE}/cmake/loom-weave.cmake")
    message(FATAL_ERROR
        "subdirectory witness: -DZEN_LOOM_SOURCE=<Loom's source tree> is required and must hold "
        "cmake/loom-weave.cmake (got '${ZEN_LOOM_SOURCE}')")
endif()

# Loom's libraries and nothing more of it: EXCLUDE_FROM_ALL builds only what the weave links.
set(ZEN_BUILD_TESTS OFF)
set(ZEN_BUILD_EXAMPLES OFF)
set(LOOM_BUILD_SESSION_TOOLS OFF)
add_subdirectory("${ZEN_LOOM_SOURCE}" loom EXCLUDE_FROM_ALL)

add_library(witness-weave SHARED weave.cpp)
target_link_libraries(witness-weave PRIVATE loom::core loom::switchboard)
loom_weave_build_contract(witness-weave)

get_target_property(verdict witness-weave LOOM_WEAVE_BUILD_CONTRACT)
if(NOT verdict MATCHES "^(applied|not applicable)")
    message(FATAL_ERROR
        "subdirectory witness: the contract's verdict on witness-weave is '${verdict}', neither "
        "applied nor not applicable, on a toolchain Loom's own weaves are built with")
endif()
message(STATUS "subdirectory witness: the contract's verdict on witness-weave: ${verdict}")

# Loom's own `loom` target took its runtime in Loom's directory, where loom-weave.cmake set the
# default; the weave took its own from the function, called here. An empty one is no runtime named,
# and then the generator's default chooses, which is not the one Loom's libraries carry.
if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
    get_target_property(loom_runtime loom MSVC_RUNTIME_LIBRARY)
    get_target_property(weave_runtime witness-weave MSVC_RUNTIME_LIBRARY)
    if(NOT loom_runtime MATCHES "^MultiThreaded" OR loom_runtime MATCHES "DLL" OR
       NOT weave_runtime STREQUAL loom_runtime)
        message(FATAL_ERROR
            "subdirectory witness: on the MSVC ABI the weave names the C++ runtime "
            "'${weave_runtime}' and Loom's libraries, which it links, '${loom_runtime}'. Every "
            "object of one image must name the same one, the static runtime a weave carries.")
    endif()
    message(STATUS "subdirectory witness: the weave and Loom's libraries both name "
                   "'${weave_runtime}'")
endif()
