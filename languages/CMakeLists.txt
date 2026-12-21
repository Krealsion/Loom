# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (c) 2026 Joshua DeMoss
#
# Weaves written in other languages, with their witnesses, inside Loom's own build: added by
# tests/CMakeLists.txt, where the kernel is built. A language is built where its compiler is found,
# and otherwise declared absent, by name, here and in the test population: its gate is off, so its
# entries are absent, never passed.
#
#   odin    an Odin compiler found (LOOM_ODIN_COMPILER, or `odin` on PATH): languages/odin
#   mixed   the `odin` gate and the `python` gate both on: languages/mixed, weaves in three
#           languages on one session's bus
#
# Each folder that builds a loadable weave says so (LOOM_LANGUAGE_DIRECTORIES), so the weave
# build contract's population sweep reads its targets as it reads tests/ (POP-05).

if(NOT TARGET zen-kernel)
    return()
endif()
enable_language(C) # the ABI mirror's C half, and the C compiler Odin may link through

include(${CMAKE_CURRENT_SOURCE_DIR}/odin/cmake/loom-odin.cmake)
if(LOOM_ODIN_FOUND)
    message(STATUS "loom: Odin weaves are built with ${LOOM_ODIN_COMPILER}")
    add_subdirectory(odin)
    set_property(GLOBAL APPEND PROPERTY LOOM_LANGUAGE_DIRECTORIES
                 ${CMAKE_CURRENT_SOURCE_DIR}/odin)
    list(APPEND ZEN_POPULATION_GATES odin)
else()
    message(STATUS "loom: no Odin compiler found -- Odin weaves and their witnesses are DECLARED "
                   "ABSENT here (set LOOM_ODIN_COMPILER to build them)")
endif()

# ---- languages/mixed: an Odin greeter and a C++ one, asked from Python through a session -----
if(LOOM_ODIN_FOUND)
    loom_odin_weave(odin-greeter mixed/odin-greeter)
    add_library(cpp-greeter SHARED mixed/cpp_greeter.cpp)
    target_link_libraries(cpp-greeter PRIVATE loom::core loom::switchboard)
    set_target_properties(cpp-greeter PROPERTIES
        PREFIX ""
        LIBRARY_OUTPUT_DIRECTORY "${LOOM_ODIN_WEAVES}"
        RUNTIME_OUTPUT_DIRECTORY "${LOOM_ODIN_WEAVES}")
    loom_weave_build_contract(cpp-greeter)
    set_property(GLOBAL APPEND PROPERTY LOOM_LANGUAGE_DIRECTORIES ${CMAKE_CURRENT_SOURCE_DIR})
    if("python" IN_LIST ZEN_POPULATION_GATES)
        list(APPEND ZEN_POPULATION_GATES mixed)
        add_test(NAME languages_together COMMAND ${zen_session_python}
            ${CMAKE_CURRENT_SOURCE_DIR}/mixed/demo.py
            --host $<TARGET_FILE:loom-host>
            --runs $<TARGET_FILE:loom-runs>
            --runtime ${CMAKE_BINARY_DIR}/session-tools/python
            --odin-greeter ${LOOM_ODIN_WEAVES}/odin-greeter${LOOM_ODIN_SUFFIX}
            --cpp-greeter $<TARGET_FILE:cpp-greeter>
            --work ${CMAKE_CURRENT_BINARY_DIR}/together-work)
        set_tests_properties(languages_together PROPERTIES TIMEOUT 240
            PASS_REGULAR_EXPRESSION "languages/together: passed")
    else()
        message(STATUS "loom: no Python for the session tooling -- languages_together is DECLARED "
                       "ABSENT here")
    endif()
endif()

set(ZEN_POPULATION_GATES "${ZEN_POPULATION_GATES}" PARENT_SCOPE)
