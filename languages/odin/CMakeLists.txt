# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (c) 2026 Joshua DeMoss
#
# Weaves written in Odin: the examples, the C++ twins the witnesses compare them with, and the
# witnesses. Built two ways: inside Loom's own build, where `languages/` adds this folder when the
# kernel is built and an Odin compiler is found; or on its own against an installed Loom package,
# `cmake -S <this folder> -DCMAKE_PREFIX_PATH=<Loom prefix>`. The Odin package itself is `loom/`,
# which a weave imports; it needs no build of its own.

cmake_minimum_required(VERSION 3.16)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(loom-odin LANGUAGES C CXX)
    find_package(loom REQUIRED)
    enable_testing()
    if(NOT TARGET loom::kernel)
        message(FATAL_ERROR
            "loom-odin: the Loom package found has no kernel (loom::kernel), so nothing here could "
            "load a weave. On Windows Loom builds it with LOOM_ENABLE_WINDOWS_KERNEL.")
    endif()
    include(cmake/loom-odin.cmake)
    if(NOT LOOM_ODIN_FOUND)
        message(FATAL_ERROR "loom-odin: no Odin compiler: name it with LOOM_ODIN_COMPILER")
    endif()
endif()

# An example's host is C++ against Loom, as Loom's own examples are hosts; its weaves are Odin.
# Each takes the folder the weaves were built in.
function(loom_odin_example name)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE loom::kernel loom::switchboard loom::core)
    target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/examples")
endfunction()

loom_odin_weave(responder examples/sixty_seconds/responder)
loom_odin_weave(listener examples/sixty_seconds/listener)
loom_odin_example(odin-sixty-seconds examples/sixty_seconds/run.cpp)
add_dependencies(odin-sixty-seconds responder listener)
loom_odin_weave(heartbeat-responder examples/heartbeat/responder)
loom_odin_weave(heartbeat-collector examples/heartbeat/collector)
loom_odin_example(odin-heartbeat examples/heartbeat/run.cpp)
add_dependencies(odin-heartbeat heartbeat-responder heartbeat-collector)
loom_odin_weave(answering-station examples/answering/station)
loom_odin_weave(answering-chef examples/answering/chef)
loom_odin_example(odin-answering examples/answering/run.cpp)
add_dependencies(odin-answering answering-station answering-chef)

add_test(NAME odin_example_sixty_seconds COMMAND odin-sixty-seconds "${LOOM_ODIN_WEAVES}")
set_tests_properties(odin_example_sixty_seconds PROPERTIES
    PASS_REGULAR_EXPRESSION "responder handled 1, listener handled 1")
add_test(NAME odin_example_heartbeat COMMAND odin-heartbeat "${LOOM_ODIN_WEAVES}")
set_tests_properties(odin_example_heartbeat PROPERTIES
    PASS_REGULAR_EXPRESSION "collector handled Pong 7.*revived=true")
add_test(NAME odin_example_answering COMMAND odin-answering "${LOOM_ODIN_WEAVES}")
set_tests_properties(odin_example_answering PROPERTIES
    PASS_REGULAR_EXPRESSION "answered: station at heat 0.*answered: station at heat 250")

# The witnesses' weaves: each written once in Odin and once in C++, beside each other.
set(loom_odin_twins answerer asker wrongdoer maker caller)
set(loom_odin_witness_weaves "")
foreach(weave IN LISTS loom_odin_twins)
    loom_odin_weave(${weave}-odin tests/weaves/odin/${weave})
    add_library(${weave}-cpp SHARED tests/weaves/cpp/${weave}.cpp)
    target_link_libraries(${weave}-cpp PRIVATE loom::core loom::switchboard)
    set_target_properties(${weave}-cpp PROPERTIES
        PREFIX ""
        LIBRARY_OUTPUT_DIRECTORY "${LOOM_ODIN_WEAVES}"
        RUNTIME_OUTPUT_DIRECTORY "${LOOM_ODIN_WEAVES}")
    loom_weave_build_contract(${weave}-cpp)
    list(APPEND loom_odin_witness_weaves ${weave}-odin ${weave}-cpp)
endforeach()

add_executable(odin-parity tests/parity.cpp)
target_link_libraries(odin-parity PRIVATE loom::kernel loom::switchboard loom::core ${CMAKE_DL_LIBS})
add_dependencies(odin-parity ${loom_odin_witness_weaves})
add_test(NAME odin_parity COMMAND odin-parity "${LOOM_ODIN_WEAVES}")

add_executable(odin-hostile tests/hostile.cpp)
target_link_libraries(odin-hostile PRIVATE loom::core loom::switchboard ${CMAKE_DL_LIBS})
add_dependencies(odin-hostile ${loom_odin_witness_weaves})
add_test(NAME odin_hostile COMMAND odin-hostile "${LOOM_ODIN_WEAVES}")

# The mirror of Loom's C ABI and C door the package keeps by hand, held to the headers: a C program
# prints the headers' versions, constants and each mirrored struct's size and field offsets, an Odin
# one prints the package's, and the two must say the same, line for line.
add_executable(odin-abi-layout-c tests/abi_layout.c)
target_link_libraries(odin-abi-layout-c PRIVATE loom::c)
set(loom_odin_layout "${LOOM_ODIN_WEAVES}/abi-layout-odin${CMAKE_EXECUTABLE_SUFFIX}")
add_custom_command(OUTPUT "${loom_odin_layout}"
    COMMAND ${LOOM_ODIN_RUN} "${LOOM_ODIN_COMPILER}" build "${CMAKE_CURRENT_SOURCE_DIR}/tests/abi_layout"
            "-out:${loom_odin_layout}" "${LOOM_ODIN_LINK}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/abi_layout/abi_layout.odin" ${LOOM_ODIN_PACKAGE_SOURCES}
    COMMENT "Odin's layout of the ABI mirror"
    VERBATIM)
add_custom_target(odin-abi-layout ALL DEPENDS "${loom_odin_layout}")
add_dependencies(odin-abi-layout odin-abi-layout-c responder) # responder puts the door's DLL beside it
add_test(NAME odin_abi_mirror COMMAND ${CMAKE_COMMAND}
    "-DZEN_C_LAYOUT=$<TARGET_FILE:odin-abi-layout-c>" "-DZEN_ODIN_LAYOUT=${loom_odin_layout}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_abi_mirror.cmake")

# Not a test: what a message costs through an Odin weave beside its C++ twin.
add_executable(odin-measure tests/measure.cpp)
target_link_libraries(odin-measure PRIVATE loom::kernel loom::switchboard loom::core)
add_dependencies(odin-measure answerer-odin answerer-cpp)
