cmake_minimum_required(VERSION 3.16)

# ---- the release number ---------------------------------------------------
# One number names a build everywhere: X.Y.N, the same in Loom and Zengine. X.Y is the release
# series, kept here alone and equal to Zengine's; a person moves it, in both repositories. N is
# the package's, read from the tag the package is published as, and given as LOOM_PACKAGE_VERSION.
# A build given none is no package: its version is the series alone, and `loom-host --version`
# says it is no package.
set(LOOM_SERIES 0.2)
set(LOOM_PACKAGE_VERSION "" CACHE STRING
    "The package's release number, X.Y.N in the series LOOM_SERIES; empty when it is no package")
if(LOOM_PACKAGE_VERSION STREQUAL "")
    set(loom_release_number ${LOOM_SERIES})
else()
    string(REPLACE "." "[.]" loom_series_pattern "${LOOM_SERIES}")
    if(NOT LOOM_PACKAGE_VERSION MATCHES "^${loom_series_pattern}[.](0|[1-9][0-9]*)$")
        message(FATAL_ERROR "loom: LOOM_PACKAGE_VERSION names the package's release number, "
                            "${LOOM_SERIES}.N in this series (LOOM_SERIES, CMakeLists.txt); it is "
                            "'${LOOM_PACKAGE_VERSION}'")
    endif()
    set(loom_release_number ${LOOM_PACKAGE_VERSION})
endif()

project(loom
    VERSION ${loom_release_number}
    DESCRIPTION "Self-describing-value-and-gate core for Zen"
    LANGUAGES CXX)

# ---- Project-wide policy --------------------------------------------------

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The kernel loads Weaves from shared libraries, which statically link the core.
# Build everything position-independent so the static libraries can be pulled
# into a .so.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Standard install layout (lib/, include/, bin/). Pulled in here rather than beside the install
# rules because the exported targets below carry an INSTALL_INTERFACE include path.
include(GNUInstallDirs)

# The weave build contract (KERN-05). ONE definition, included here for the build tree and
# installed beside loomConfig.cmake for the stranger, so the two paths cannot come to mean
# different things -- the same identity argument the EXPORT_NAMEs make for the targets. Loom's
# own dynamic-weave fixtures call it too: the house builds its weaves through exactly the surface
# it hands a guest. On the MSVC ABI it also makes the static C++ runtime this build's default.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/loom-weave.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/loom-wasm.cmake)
# Built inside another project, Loom's libraries are linked by that project's images too, so on
# the MSVC ABI they take the same default runtime there, as a project finding the package does.
get_directory_property(zen_parent_directory PARENT_DIRECTORY)
if(zen_parent_directory AND DEFINED LOOM_MSVC_RUNTIME_LIBRARY)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "${CMAKE_MSVC_RUNTIME_LIBRARY}" PARENT_SCOPE)
endif()

option(ZEN_WERROR    "Treat warnings as errors (CI default)"        ON)
option(ZEN_SANITIZE  "Build with -fsanitize=address,undefined"     OFF)
option(ZEN_BUILD_TESTS    "Build the test suite"                    ON)
option(ZEN_BUILD_EXAMPLES "Build the examples"                      ON)

# Warnings that every Zen target inherits. The library earns trust by being
# clean under the strictest reasonable flags.
add_library(zen-warnings INTERFACE)
target_compile_options(zen-warnings INTERFACE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion>
    $<$<AND:$<CXX_COMPILER_ID:GNU,Clang>,$<BOOL:${ZEN_WERROR}>>:-Werror>
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive->
    $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<BOOL:${ZEN_WERROR}>>:/WX>)
# A COFF object holds a limited number of sections, and a heavily templated unit built with `-g`
# (src/host/host_main.cpp under the Windows kernel) passes it; MinGW's `-mbig-obj` and MSVC's
# `/bigobj` lift it, for every source, because the ceiling is the toolchain's and the next header
# to grow meets it elsewhere. ELF has none, so the Linux lanes ask for nothing.
if(MINGW)
    target_compile_options(zen-warnings INTERFACE -Wa,-mbig-obj)
endif()
if(MSVC)
    target_compile_options(zen-warnings INTERFACE /bigobj)
endif()

# Sanitizers, applied to compile and link of everything that opts in.
add_library(zen-sanitize INTERFACE)
if(ZEN_SANITIZE)
    target_compile_options(zen-sanitize INTERFACE
        -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
    target_link_options(zen-sanitize INTERFACE
        -fsanitize=address,undefined)
endif()

# ---- The library ----------------------------------------------------------

add_library(loom
    src/schema.cpp
    src/value.cpp
    src/gate.cpp
    src/registry.cpp
    src/serialize.cpp
    src/content_id.cpp
    src/detail/json.cpp
    src/detail/base64.cpp
    src/detail/binary.cpp)

target_include_directories(loom
    PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_compile_features(loom PUBLIC cxx_std_20)

# The public shape macros need a conforming preprocessor: ZEN_EXPOSE and ZEN_HIDE dispatch on
# C++20 `__VA_OPT__` (include/zen/weave/shape.hpp), which MSVC's default traditional preprocessor
# does not implement, and `/permissive-` does not imply it. It rides PUBLIC on `loom`, so a
# stranger gets it through find_package(loom), and not on zen-warnings or the weave contract,
# since every user of the macros needs it. `$<CXX_COMPILER_ID:MSVC>` is false for clang-cl, whose
# preprocessor already implements `__VA_OPT__`.
target_compile_options(loom PUBLIC
    $<$<CXX_COMPILER_ID:MSVC>:/Zc:preprocessor>)

target_link_libraries(loom
    PUBLIC  zen-sanitize
    PRIVATE zen-warnings)

add_library(loom::core ALIAS loom)

# ---- The switchboard (the first live boundary) ----------------------------

add_library(zen-switchboard
    src/switchboard/asks.cpp
    src/switchboard/calls.cpp
    src/switchboard/derived_claims.cpp
    src/switchboard/sense.cpp
    src/switchboard/speech.cpp
    src/switchboard/switchboard.cpp
    src/switchboard/transfer.cpp)

target_include_directories(zen-switchboard
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
           $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

target_compile_features(zen-switchboard PUBLIC cxx_std_20)
target_link_libraries(zen-switchboard
    PUBLIC  loom zen-sanitize
    PRIVATE zen-warnings)

add_library(loom::switchboard ALIAS zen-switchboard)

# ---- The substrate itself is built under the weave contract (KERN-05) ------------------
# A weave statically links these two, so their objects land inside the loadable image. On ELF
# their libstdc++ inline variables and template statics bind STB_GNU_UNIQUE unless the contract
# applies, keeping the whole image resident after dlclose; on the MSVC ABI they are built for the
# static runtime the image carries. It rides the installed libraries too: a stranger contracts
# only their own sources.
loom_weave_build_contract(loom)
loom_weave_build_contract(zen-switchboard)

# ---- The kernel and isolation (dynamic loading; namespaces and cgroups are Linux-only) ---------
# The kernel's home is Linux (dlopen, with the isolation stack beneath it). On Windows it is an
# explicit opt-in development backend (LoadLibrary) with no isolation, which it never claims
# (Kernel::containment_note() says so). The option is off by default on every platform.
option(LOOM_ENABLE_WINDOWS_KERNEL
       "Build the Windows kernel backend (LoadLibrary). Development/demo only — no isolation."
       OFF)

if(NOT WIN32 OR LOOM_ENABLE_WINDOWS_KERNEL)

# The kernel (dynamic library loading + the C ABI + hot-reload).
add_library(zen-kernel
    src/kernel/kernel.cpp
    src/kernel/admission.cpp)
if(WIN32)
    target_sources(zen-kernel PRIVATE src/kernel/windows_loader.cpp)
else()
    target_sources(zen-kernel PRIVATE src/kernel/posix_loader.cpp)
endif()

target_include_directories(zen-kernel
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)

target_compile_features(zen-kernel PUBLIC cxx_std_20)
target_link_libraries(zen-kernel
    PUBLIC  loom zen-switchboard zen-sanitize
    PRIVATE zen-warnings ${CMAKE_DL_LIBS})

add_library(loom::kernel ALIAS zen-kernel)

if(WIN32)
    # Impossible to miss, on purpose: this configuration hosts weaves with no sandbox.
    # (ASCII only, like every runtime honesty string: it must render on any console.)
    message(STATUS "loom: WINDOWS KERNEL BACKEND ENABLED - development/demo only. "
                   "Containment: unisolated; process-level only; no sandbox.")
endif()

endif() # kernel (Linux always; Windows under LOOM_ENABLE_WINDOWS_KERNEL)

# ---- The kernel's WebAssembly backend (a weave built as a wasm32 module, run by Wasmtime) -------
# A third kind of image beside a shared library: `Kernel::load` opens a module as it opens a
# library, drives it through the same descriptor, and gives it no reach but the host table's
# doors (src/kernel/wasm_box.hpp). Off by default; a kernel without it refuses a module in words.
# LOOM_WASMTIME_DIR names an unpacked Wasmtime C API release, the version and digest
# docs/guides/tools.md pins.
option(LOOM_ENABLE_WASM
       "Build the kernel's WebAssembly backend (Wasmtime's C API, at LOOM_WASMTIME_DIR)" OFF)
set(LOOM_WASMTIME_DIR "" CACHE PATH "An unpacked Wasmtime C API release (its include/ and lib/)")
# For a host that is itself loaded, unloaded and loaded again. Wasmtime starts threads of its own that
# last as long as the process, so an image that carries it is never unloaded, and each new one
# brings them again. MSVC's build uses the shared library always.
option(LOOM_WASMTIME_SHARED "On Linux, link Wasmtime's shared library instead of its archive" OFF)
if(LOOM_ENABLE_WASM)
    if(NOT TARGET zen-kernel)
        message(FATAL_ERROR "loom: LOOM_ENABLE_WASM is a kernel backend, and this build has no "
                            "kernel (on Windows it needs LOOM_ENABLE_WINDOWS_KERNEL too)")
    endif()
    if(NOT EXISTS "${LOOM_WASMTIME_DIR}/include/wasmtime.h")
        message(FATAL_ERROR "loom: LOOM_ENABLE_WASM needs LOOM_WASMTIME_DIR to name an unpacked "
                            "Wasmtime C API release; '${LOOM_WASMTIME_DIR}' holds no "
                            "include/wasmtime.h (docs/guides/tools.md)")
    endif()
    target_sources(zen-kernel PRIVATE src/kernel/wasm_box.cpp)
    target_compile_definitions(zen-kernel PRIVATE LOOM_ENABLE_WASM=1)
    target_include_directories(zen-kernel PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_include_directories(zen-kernel SYSTEM PRIVATE "${LOOM_WASMTIME_DIR}/include")
    if(MSVC)
        # The release's DLL: its static archive is built for the DLL C runtime, and Loom's MSVC
        # build carries the static one (cmake/loom-weave.cmake). It is loaded when a program
        # first opens a module, so a program that never does needs no wasmtime.dll; one that does
        # finds it beside itself (loom_wasm_runtime_beside).
        target_link_libraries(zen-kernel PRIVATE "${LOOM_WASMTIME_DIR}/lib/wasmtime.dll.lib")
        target_link_libraries(zen-kernel INTERFACE delayimp)
        target_link_options(zen-kernel INTERFACE /DELAYLOAD:wasmtime.dll)
        set(LOOM_WASMTIME_RUNTIME "${LOOM_WASMTIME_DIR}/lib/wasmtime.dll")
    elseif(WIN32)
        target_link_libraries(zen-kernel PRIVATE "${LOOM_WASMTIME_DIR}/lib/libwasmtime.a"
                              ws2_32 advapi32 userenv ntdll shell32 ole32 bcrypt)
    elseif(LOOM_WASMTIME_SHARED)
        # The release's library names itself nothing, so it is found by search and not by its path:
        # what is linked then asks for `libwasmtime.so`, and not for a file of this machine's.
        find_package(Threads REQUIRED)
        target_link_libraries(zen-kernel PRIVATE "-L${LOOM_WASMTIME_DIR}/lib" -l:libwasmtime.so
                              Threads::Threads ${CMAKE_DL_LIBS} m)
        set(LOOM_WASMTIME_RUNTIME "${LOOM_WASMTIME_DIR}/lib/libwasmtime.so")
    else()
        find_package(Threads REQUIRED)
        target_link_libraries(zen-kernel PRIVATE "${LOOM_WASMTIME_DIR}/lib/libwasmtime.a"
                              Threads::Threads ${CMAKE_DL_LIBS} m)
    endif()
    message(STATUS "loom: the kernel's WebAssembly backend is built (${LOOM_WASMTIME_DIR})")
endif()

# A program linking the kernel finds what the backend needs beside it at run time.
function(loom_wasm_runtime_beside target)
    if(LOOM_WASMTIME_RUNTIME)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LOOM_WASMTIME_RUNTIME}"
                    "$<TARGET_FILE_DIR:${target}>"
            VERBATIM)
    endif()
endfunction()

# ---- Linux-only substrate: isolation (fork, mount/pid/net namespaces, cgroup-v2) ---------------
# Isolation is the security story and is deliberately not ported: the OS sandbox, its enforced
# guarantees and the out-of-process host exist only where the Linux facilities do.
if(NOT WIN32)

# Isolation (out-of-process Weave hosting + crash supervision). The host-side library: the IPC
# channel, the proxy Weave, and the supervisor. It reuses the kernel's header-only schema codec to
# reconstruct a child's schemas; it does not depend on the kernel's compiled code.
add_library(zen-isolation
    src/isolation/channel.cpp
    src/isolation/grant_record.cpp
    src/isolation/host.cpp
    src/isolation/sandbox.cpp)

target_include_directories(zen-isolation
    PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src) # detail/sha256.hpp (grant-key digest), like loom

target_compile_features(zen-isolation PUBLIC cxx_std_20)
target_link_libraries(zen-isolation
    PUBLIC  loom zen-switchboard zen-sanitize
    PRIVATE zen-warnings)

add_library(loom::isolation ALIAS zen-isolation)

endif() # NOT WIN32 (isolation)

# ---- The terminal core: an ordinary participant a presentation can drive --------
# A TerminalSession holds no Switchboard, no tap, no renderer and no frontend: an ordinary weave
# with one identity, one grant, a supplied vocabulary and its own transcript, over the typed
# composer. It is a library because more than one presentation drives it. It links the bus for
# one reason, in one file: the host-wiring channel (src/terminal/host_channel.cpp), where
# `Switchboard::send_as` lives out of every participant-side header's reach.
add_library(zen-terminal
    src/terminal/composer.cpp
    src/terminal/session.cpp
    src/terminal/host_channel.cpp)
target_include_directories(zen-terminal
    PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_features(zen-terminal PUBLIC cxx_std_20)
target_link_libraries(zen-terminal
    PUBLIC  loom zen-switchboard zen-sanitize
    PRIVATE zen-warnings)
add_library(loom::terminal ALIAS zen-terminal)

# A consumer's weave links it, so its objects land inside that image (LOOM_PACKAGE_LIBRARIES).
loom_weave_build_contract(zen-terminal)

# ---- History: what the host knows, and what it keeps -----------
# Two owners, one library, neither reading the other: `loom::Recorder` is volatile working
# memory, `loom::Logger` the durable selected record, both tap consumers beside the console. It
# links the bus and the core and nothing else from this tree, so a history lens cannot become a
# presentation. Exported, because consumers reach it through find_package(loom).
add_library(zen-history
    src/history/record.cpp
    src/history/recorder.cpp
    src/history/logger.cpp
    src/history/dump.cpp)
target_include_directories(zen-history
    PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_features(zen-history PUBLIC cxx_std_20)
target_link_libraries(zen-history
    PUBLIC  loom zen-switchboard zen-sanitize
    PRIVATE zen-warnings)
add_library(loom::history ALIAS zen-history)

# Installed for a weave to link, as zen-terminal is (LOOM_PACKAGE_LIBRARIES).
loom_weave_build_contract(zen-history)

# ---- Console: its tree, the engine, then a terminal ------------
# The console's interface as a tree of intent and relationship (zen/console/tree.hpp), in a target
# of its own that depends only on the standard library, so the terminal renderer below links the
# tree and never the engine.
add_library(zen-console-tree src/console/tree.cpp)
target_include_directories(zen-console-tree
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(zen-console-tree PUBLIC cxx_std_20)
target_link_libraries(zen-console-tree
    PUBLIC  zen-sanitize
    PRIVATE zen-warnings)

# A message-native bus participant (discover, compose, gate-send, receive replies into an indexed
# buffer), built frontend-agnostic so any frontend reuses the engine. It emits its own interface
# as its tree (ui.cpp).
add_library(zen-console
    src/console/console.cpp
    src/console/ui.cpp)
target_include_directories(zen-console
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(zen-console PUBLIC cxx_std_20)
# ...and zen-terminal, for the one typed composer both use. The dependency runs this way only:
# the terminal core knows nothing about a console, a tap or a UI tree.
target_link_libraries(zen-console
    PUBLIC  loom zen-switchboard zen-terminal zen-console-tree zen-sanitize
    PRIVATE zen-warnings)
add_library(loom::console ALIAS zen-console)

# The terminal frontend: a thin REPL over the engine that exercises discovery, guided send,
# one-liners, the buffer and the tap as text.
add_executable(zen-console-term src/console/console_term.cpp)
target_link_libraries(zen-console-term
    PRIVATE zen-console zen-switchboard loom zen-warnings zen-sanitize)

# The shared TUI renderer + the TerminalBackend seam, as a small library BOTH consoles link: the
# in-process TUI and the remote console differ ONLY in transport + I/O loop, never in rendering. The
# renderer (tui_render.cpp) lays the console's widget tree out to cells — the only place
# positions and cells exist; the render/controller logic lives in zen-console so it stays headlessly
# testable. All platform terminal control lives behind the seam (terminal.hpp): a POSIX backend on
# non-Windows, a Win32 Console backend on Windows; make_terminal() is the only per-platform symbol.
add_library(zen-tui STATIC src/console/tui_render.cpp)
if(WIN32)
    target_sources(zen-tui PRIVATE src/console/terminal_windows.cpp)
else()
    target_sources(zen-tui PRIVATE src/console/terminal_posix.cpp)
endif()
# The renderer consumes the TREE, not the console engine: a one-way dependency. (The console
# frontends link zen-tui AND zen-console side by side.)
target_link_libraries(zen-tui
    PUBLIC  zen-console-tree zen-sanitize
    PRIVATE zen-warnings)

# The first user seat, running: a host that boots a weaver's console, a Weaver
# holding one GrantAuthority, one governed session and one service — and then gets out of the
# way. It is a HOST, not a library: the durable artifacts are the header-only Weaver
# (include/zen/weaver/) and the console engine it drives, both of which this file only mounts.
# Its REPL is deliberately shape-agnostic — there is no approve/grant/revoke command, because
# the weaver composes the ordinary registered policy shapes like any others.
add_executable(zen-weaver-demo src/weaver/weaver_demo.cpp)
target_link_libraries(zen-weaver-demo
    PRIVATE zen-console zen-switchboard loom zen-warnings zen-sanitize)

# The terminal core's console frontend: a REPL that presents the terminal core and owns none of
# its semantics. It boots its own Loom and mounts a governed session, a separate weaver seat, a
# Weaver and a service, and lets a person drive whichever participant they name; the `debug:`
# host lens is the host's own tap and registry, labelled so. It links the terminal core and the
# bus and nothing else from this tree.
add_executable(zen-terminal-repl src/terminal/terminal_main.cpp)
target_link_libraries(zen-terminal-repl
    PRIVATE zen-terminal zen-switchboard loom zen-warnings zen-sanitize)

# The full-screen TUI frontend (in-process): local wiring + a demo responder over the shared renderer.
add_executable(zen-console-tui src/console/console_tui.cpp)
target_link_libraries(zen-console-tui
    PRIVATE zen-tui zen-console zen-switchboard loom zen-warnings zen-sanitize)

# ---- loom-host: the supplied host, and the only executable this project installs -----
# The answer to "I installed Loom, now what?": it reads a boot plan the person wrote, starts what
# it names in order, and gives them a console with authority in it. It links the console engine,
# the terminal core and, where there is one, the kernel; ZEN_HOST_HAS_KERNEL says which, and a
# host without one still runs and says why it can load nothing.

# The host's deciding half, installed so a second host keeps its person's decisions the same way
# (include/zen/host/): the authority store and its admission policy, the `authority` command over
# it, the warden that installs a decision on the bus, `store_lock` (who owns these decisions),
# `line_input` (reading a command without stopping the bus) and `reactor` (the one wait a host rests
# in between turns). The parser of the store's file is shared with the boot plan and stays a private
# header here.
add_library(zen-host-policy STATIC
    src/host/authority.cpp
    src/host/authority_command.cpp
    src/host/config_file.cpp
    src/host/line_input.cpp
    src/host/reactor.cpp
    src/host/store_lock.cpp)
target_include_directories(zen-host-policy
    PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/host)
target_compile_features(zen-host-policy PUBLIC cxx_std_20)
target_link_libraries(zen-host-policy
    PUBLIC  loom zen-switchboard zen-sanitize
    PRIVATE zen-warnings)
if(WIN32)
    # The one wait takes the dispatch thread's window messages (MsgWaitForMultipleObjectsEx).
    target_link_libraries(zen-host-policy PRIVATE user32)
endif()
add_library(loom::host-policy ALIAS zen-host-policy)
# Installed for a weave to link, as zen-terminal is (LOOM_PACKAGE_LIBRARIES).
loom_weave_build_contract(zen-host-policy)

# What stays loom-host's own, as a library the suite reaches: the boot plan's parser and the
# session files serve mode writes. `main()` stays in the executable, driven as a
# real process by tests/host_process/.
add_library(zen-host-boot STATIC
    src/host/boot_plan.cpp
    src/host/session_files.cpp)
target_include_directories(zen-host-boot
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src/host>)
target_compile_features(zen-host-boot PUBLIC cxx_std_20)
target_link_libraries(zen-host-boot
    PUBLIC  zen-host-policy zen-sanitize
    PRIVATE zen-warnings)
if(WIN32)
    # The session key's owner-only security descriptor (src/host/session_files.cpp).
    target_link_libraries(zen-host-boot PRIVATE advapi32)
endif()

# Both builds of this host: one source, one link line, `ZEN_HOST_HAS_KERNEL` included. It links
# the history pair and the bridge: the host mounts Loom's own Recorder and Logger (from the plan's
# `history` section) and holds a LinkWeave per `links` row (src/host/link.hpp).
function(loom_add_host_executable target)
    add_executable(${target} src/host/host_main.cpp)
    target_link_libraries(${target}
        PRIVATE zen-host-boot zen-console zen-terminal zen-history zen-bridge zen-switchboard loom
                zen-warnings zen-sanitize)
    if(TARGET zen-kernel)
        target_link_libraries(${target} PRIVATE zen-kernel)
        target_compile_definitions(${target} PRIVATE ZEN_HOST_HAS_KERNEL=1)
        loom_wasm_runtime_beside(${target})
    else()
        target_compile_definitions(${target} PRIVATE ZEN_HOST_HAS_KERNEL=0)
    endif()
    # What the host says it is: the release number, and whether this build is a package.
    set(loom_host_packaged 1)
    if(LOOM_PACKAGE_VERSION STREQUAL "")
        set(loom_host_packaged 0)
    endif()
    target_compile_definitions(${target} PRIVATE
        "LOOM_HOST_RELEASE=\"${PROJECT_VERSION}\""
        "LOOM_HOST_PACKAGED=${loom_host_packaged}")
endfunction()
loom_add_host_executable(loom-host)

# ---- loom-runs: the run manager a session host boots, and the Python session tooling ---------
# Optional: `loom-host --serve` serves clients with or without it. `loom-runs` is an ordinary
# loadable weave that starts each run's worker as a Python process; `python/loom_session` is the
# client library, the CLI and the worker's runtime. Building needs no Python, only running a tool
# does (docs/guides/sessions.md). A loadable weave needs the kernel, so this rides it.
option(LOOM_BUILD_SESSION_TOOLS
       "Build the run manager (loom-runs) and install the Python session tooling" ON)
if(LOOM_BUILD_SESSION_TOOLS AND TARGET zen-kernel)
    # The manager's own machinery -- the catalog and the worker process -- as a library the suite
    # reaches too. Its objects land inside the loadable image, so it takes the weave contract.
    add_library(zen-runs STATIC
        src/runs/catalog.cpp
        src/runs/process.cpp)
    target_include_directories(zen-runs
        PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
               $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src/runs>)
    target_compile_features(zen-runs PUBLIC cxx_std_20)
    target_link_libraries(zen-runs
        PUBLIC  loom zen-switchboard zen-sanitize
        PRIVATE zen-warnings ${CMAKE_DL_LIBS})
    loom_weave_build_contract(zen-runs)

    add_library(loom-runs MODULE src/runs/runs_weave.cpp)
    target_link_libraries(loom-runs PRIVATE zen-runs loom zen-switchboard zen-warnings zen-sanitize)
    loom_weave_build_contract(loom-runs)
    # One directory holds the artifact and, beside it, the runtime it starts workers with --
    # `<dir>/python/loom_session` -- in the build tree exactly as in an installed prefix, so the
    # manager finds it the same way in both.
    set(loom_session_tools_dir ${CMAKE_BINARY_DIR}/session-tools)
    set_target_properties(loom-runs PROPERTIES
        PREFIX ""
        LIBRARY_OUTPUT_DIRECTORY ${loom_session_tools_dir}
        RUNTIME_OUTPUT_DIRECTORY ${loom_session_tools_dir})
    # Copied on EVERY build, not only when the artifact relinks: the Python is edited on its own,
    # and a runtime older than its sources is exactly the stale copy this must never serve.
    add_custom_target(loom-session-runtime ALL
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${CMAKE_CURRENT_SOURCE_DIR}/python/loom_session
                ${loom_session_tools_dir}/python/loom_session
        COMMENT "Placing the loom_session runtime beside loom-runs")
    add_dependencies(loom-runs loom-session-runtime)
endif()

# ---- The bridge: a bus reached over a socket ---------------------------------------------
# Portable: the bridge protocol crosses the host boundary over POSIX sockets or Winsock (ws2_32),
# on an AF_UNIX socket or loopback TCP; the bridge host listens on 127.0.0.1 only. `zen-bridge`
# is the crossing (the framed channel, the host side with its admission seam, the console-free
# client and the link envelope) and links only the bus and the core, so it is exported.
# `zen-bridge-console` is the weaver's console over it, and stays home with the console.
add_library(zen-bridge
    src/bridge/channel.cpp
    src/bridge/server.cpp
    src/bridge/client.cpp)
target_include_directories(zen-bridge
    PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_features(zen-bridge PUBLIC cxx_std_20)
target_link_libraries(zen-bridge
    PUBLIC  loom zen-switchboard zen-sanitize
    PRIVATE zen-warnings)
if(WIN32)
    target_link_libraries(zen-bridge PUBLIC ws2_32)
endif()
add_library(loom::bridge ALIAS zen-bridge)
# Installed for a weave to link, as zen-terminal is (LOOM_PACKAGE_LIBRARIES).
loom_weave_build_contract(zen-bridge)

add_library(zen-bridge-console
    src/bridge/remote_console.cpp)
target_include_directories(zen-bridge-console
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(zen-bridge-console PUBLIC cxx_std_20)
target_link_libraries(zen-bridge-console
    PUBLIC  zen-bridge zen-console loom zen-switchboard zen-sanitize
    PRIVATE zen-warnings)
add_library(loom::bridge-console ALIAS zen-bridge-console)

# A host: a bus, one demo weave and the BridgeServer, listening for remote weavers.
add_executable(zen-bridge-host src/bridge/bridge_host_main.cpp)
target_link_libraries(zen-bridge-host PRIVATE zen-bridge zen-switchboard loom zen-warnings zen-sanitize)

# A non-interactive remote weaver that drives the protocol end to end and prints PASS or FAIL.
# Portable, so it can cross a real boundary (TCP localhost).
add_executable(zen-bridge-probe src/bridge/bridge_probe_main.cpp)
target_link_libraries(zen-bridge-probe PRIVATE zen-bridge-console zen-bridge zen-console zen-switchboard loom zen-warnings zen-sanitize)

# The interactive remote console: the same ConsoleUi and renderer as the in-process TUI, with the
# engine behind a socket (RemoteConsole) and a loop that multiplexes input and the socket.
add_executable(zen-console-remote src/console/console_remote.cpp)
target_link_libraries(zen-console-remote
    PRIVATE zen-tui zen-bridge-console zen-bridge zen-console zen-switchboard loom zen-warnings zen-sanitize)

# The child executable: runs one Weave out-of-process via the kernel C ABI. It is a byte shuttler —
# it deliberately does NOT link loom; it speaks the wire format only through the protocol header
# and lets the host gate everything. Linux-only (the sandbox/hosting is POSIX; see the gate above).
if(NOT WIN32)
add_executable(zen-weave-host
    src/isolation/weave_host_main.cpp)

target_include_directories(zen-weave-host
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_compile_features(zen-weave-host PRIVATE cxx_std_20)
target_link_libraries(zen-weave-host
    PRIVATE zen-warnings zen-sanitize ${CMAKE_DL_LIBS})
endif() # NOT WIN32 (zen-weave-host)

# ---- The C door (include/zen/c/loom.h) --------------------------------------------------------
# The core reached from C and from any language that calls C. A shared library, so a weave in
# another language links it as it links any C library: its copy of the core is inside it, and on
# Windows its C++ runtime too (KERN-05). Its loom_* functions are all it exports (DOOR-01), on ELF
# by its version script, so no symbol inside it binds to another image's copy. On MinGW-w64 its
# exports are also written as a module definition, from which a linker of the MSVC ABI makes the
# import library it reads (docs/reference/c-door.md#linking-the-door).
add_library(zen-c SHARED src/c/loom_c.cpp)
set_target_properties(zen-c PROPERTIES
    OUTPUT_NAME loom-c
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(WIN32)
    set_target_properties(zen-c PROPERTIES PREFIX "") # loom-c.dll from either toolchain
endif()
target_include_directories(zen-c
    PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(zen-c PRIVATE loom zen-switchboard zen-warnings zen-sanitize)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(zen-c PRIVATE
        "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/c/exports.map")
    set_property(TARGET zen-c APPEND PROPERTY LINK_DEPENDS
                 ${CMAKE_CURRENT_SOURCE_DIR}/src/c/exports.map)
endif()
if(MINGW)
    target_link_options(zen-c PRIVATE "LINKER:--output-def,$<TARGET_FILE_DIR:zen-c>/loom-c.def")
    add_custom_command(TARGET zen-c POST_BUILD
        COMMAND ${CMAKE_COMMAND} "-DLOOM_DEF=$<TARGET_FILE_DIR:zen-c>/loom-c.def"
                "-DLOOM_DLL=$<TARGET_FILE_NAME:zen-c>" -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/loom-c-def.cmake
        VERBATIM)
endif()
add_library(loom::c ALIAS zen-c)
loom_weave_build_contract(zen-c)

# ---- The libraries the package installs for a weave to link ------------------------------
# A consumer's weave may link any of them. Each static one's objects land inside the image that
# links it, which no build graph of this tree shows, and the C door is an image the weave loads
# beside it: each is built under the reloadable-weave contract (KERN-05), and the
# `weave_population` sweep requires the contract of every one named here, read from this list and
# never from the roll (POP-05). The kernel is not one: it is the loader a host links.
set(LOOM_PACKAGE_LIBRARIES loom zen-switchboard zen-terminal zen-history zen-bridge
                           zen-host-policy zen-c)

# ---- Tests ----------------------------------------------------------------

if(ZEN_BUILD_TESTS)
    # The test build of the same source. `ZEN_HOST_FAULT` compiles the throwing participant and
    # the `fault` command; the installed `loom-host` has neither, and this target is not installed.
    loom_add_host_executable(loom-host-fault)
    target_compile_definitions(loom-host-fault PRIVATE ZEN_HOST_FAULT)
    enable_testing()
    add_subdirectory(tests)
endif()

if(ZEN_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

# Every program defined above, the tests' and the examples' among them, runs in the UTF-8 code
# page on Windows.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/loom-code-page.cmake)
loom_program_code_page()

# ---- The consumer surface: install and export (find_package(loom)) ----------------------
# Exported: only the substrate that is Loom's for good and that a consumer outside this repository
# needs: the core, the switchboard, the terminal core, history, the bridge crossing and, where
# built, the kernel. The console with its tree, the TUI and isolation stay home, so a consumer
# that leans on one fails on the default path.

# EXPORT_NAME gives the installed targets the same spellings as the in-tree ALIASes (loom::core,
# loom::switchboard), so a build from source and a build against the package resolve the same
# names.

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(loom_default_install ON)
else()
    set(loom_default_install OFF)
endif()
option(LOOM_INSTALL "Generate the install/export rules for find_package(loom)"
       ${loom_default_install})

if(LOOM_INSTALL)
    include(CMakePackageConfigHelpers)

    set_target_properties(loom            PROPERTIES EXPORT_NAME core)
    set_target_properties(zen-switchboard PROPERTIES EXPORT_NAME switchboard)
    set_target_properties(zen-terminal    PROPERTIES EXPORT_NAME terminal)
    set_target_properties(zen-history     PROPERTIES EXPORT_NAME history)
    set_target_properties(zen-bridge      PROPERTIES EXPORT_NAME bridge)
    set_target_properties(zen-host-policy PROPERTIES EXPORT_NAME host-policy)
    set_target_properties(zen-sanitize    PROPERTIES EXPORT_NAME sanitize)
    set_target_properties(zen-warnings    PROPERTIES EXPORT_NAME warnings)
    set_target_properties(zen-c           PROPERTIES EXPORT_NAME c)

    # zen-sanitize is a PUBLIC dependency of both libraries and zen-warnings survives in a static
    # library's link interface as $<LINK_ONLY:>, so both ride the export set; they are INTERFACE
    # targets, and LINK_ONLY keeps Loom's -Werror and -Wconversion off a consumer's sources.
    # zen-terminal, zen-history, zen-bridge and zen-host-policy qualify on their contents:
    # participant semantics, a history lens, a crossing and a host's standing decisions, with no
    # console or renderer in any of them.
    install(TARGETS ${LOOM_PACKAGE_LIBRARIES} zen-sanitize zen-warnings
        EXPORT loomTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    # The C door's exports as a module definition, beside its import library, for a linker of the
    # MSVC ABI linking the MinGW-w64 door.
    if(MINGW)
        install(FILES "$<TARGET_FILE_DIR:zen-c>/loom-c.def" DESTINATION ${CMAKE_INSTALL_LIBDIR})
    endif()

    # The one installed executable, not in the export set: a consumer links libraries, not a
    # host. The libraries it links and Loom does not export (zen-console, zen-console-tree) stay
    # unexported; a static host binary carries its own copy.
    install(TARGETS loom-host RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

    # THE SESSION TOOLING, WHERE IT WAS BUILT: the run manager and, beside it, the Python runtime
    # it starts workers with (`lib/loom/loom-runs.<so|dll>` and `lib/loom/python/loom_session`),
    # the human CLI's two launchers, and a small Loom-only tool package. None of it is part of
    # the export set: a consumer links nothing here, a session host loads the artifact by path.
    if(TARGET loom-runs)
        install(TARGETS loom-runs
            LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}/loom
            RUNTIME DESTINATION ${CMAKE_INSTALL_LIBDIR}/loom)
        install(DIRECTORY python/loom_session
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/loom/python
            PATTERN "__pycache__" EXCLUDE
            PATTERN "*.pyc" EXCLUDE)
        install(PROGRAMS tools/loom-session tools/loom-session.cmd
            DESTINATION ${CMAKE_INSTALL_BINDIR})
        install(DIRECTORY tools/basics tools/basics-machine
            DESTINATION ${CMAKE_INSTALL_DATADIR}/loom/tools
            PATTERN "__pycache__" EXCLUDE
            PATTERN "*.pyc" EXCLUDE)
    endif()

    # The kernel joins the export wherever it was built: always on Linux; on Windows only
    # under LOOM_ENABLE_WINDOWS_KERNEL (the opt-in development/demo backend — no isolation).
    # A consumer therefore gates on `if(TARGET loom::kernel)`, which is also the honest
    # question ("can this install host loadable weaves?").
    if(TARGET zen-kernel)
        set_target_properties(zen-kernel PROPERTIES EXPORT_NAME kernel)
        install(TARGETS zen-kernel
            EXPORT loomTargets
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
            LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()

    # The exported header closure, verified self-contained: the core, the switchboard, the
    # weave-authoring headers, and the kernel's (kernel/abi.h is the reason "*.h" matches —
    # the C ABI header is deliberately not a .hpp). The kernel headers ship on every platform
    # (they are just text); the TARGET is what a consumer must gate on. The other unexported
    # targets' headers stay home.
    install(DIRECTORY include/zen/
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/zen
        FILES_MATCHING
            PATTERN "*.hpp"
            PATTERN "*.h"
            PATTERN "remote_console.hpp" EXCLUDE
            PATTERN "console"   EXCLUDE
            PATTERN "isolation" EXCLUDE)

    # Weaves written in other languages: each language's folder, which a maker builds on against
    # this package (languages/README.md), and the mixed-language demo.
    set(LOOM_LANGUAGES_INSTALL_DIR ${CMAKE_INSTALL_DATADIR}/loom/languages)
    install(FILES languages/README.md DESTINATION ${LOOM_LANGUAGES_INSTALL_DIR})
    install(DIRECTORY languages/odin languages/mixed DESTINATION ${LOOM_LANGUAGES_INSTALL_DIR}
        PATTERN "__pycache__" EXCLUDE
        PATTERN "*.pyc" EXCLUDE)

    install(EXPORT loomTargets
        FILE loomTargets.cmake
        NAMESPACE loom::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/loom)

    # The installed programs the package names (loomConfig.cmake.in says what each one is).
    set(LOOM_HOST_INSTALL_DIR ${CMAKE_INSTALL_BINDIR})
    set(LOOM_SESSION_INSTALL_DIR ${CMAKE_INSTALL_LIBDIR}/loom)
    # Where the kernel hosts WebAssembly modules, the package builds them too, and its config says
    # so in a paragraph of its own; a package built without the backend is configured without it.
    set(LOOM_WASM_SOURCE_DIR ${CMAKE_INSTALL_DATADIR}/loom/wasm)
    set(LOOM_WASM_WEAVE_CONFIG "")
    set(LOOM_KERNEL_DEPENDENCIES "")
    if(LOOM_ENABLE_WASM AND NOT WIN32)
        # The static kernel carries Wasmtime's link line, and Threads::Threads is a target, so a
        # project finding the package finds it too.
        string(CONCAT LOOM_KERNEL_DEPENDENCIES
            "# The kernel's WebAssembly backend links Wasmtime, which needs the platform's threads.\n"
            "include(CMakeFindDependencyMacro)\n"
            "find_dependency(Threads)\n\n")
    endif()
    if(LOOM_ENABLE_WASM)
        string(CONCAT LOOM_WASM_WEAVE_CONFIG
            "# This kernel hosts WebAssembly modules (LOOM_ENABLE_WASM), and the package builds them:\n"
            "# loom_wasm_weave(<target> OUTPUT <file.wasm> SOURCES ...) compiles a weave as a module\n"
            "# with the wasi-sdk LOOM_WASI_SDK names. `if(COMMAND loom_wasm_weave)` is the question: a\n"
            "# package built without the backend has no such function.\n"
            "set(_LOOM_WASM_INCLUDE \"\${PACKAGE_PREFIX_DIR}/${CMAKE_INSTALL_INCLUDEDIR}\")\n"
            "set(_LOOM_WASM_SOURCES \"\${PACKAGE_PREFIX_DIR}/${LOOM_WASM_SOURCE_DIR}\")\n"
            "include(\"\${CMAKE_CURRENT_LIST_DIR}/loom-wasm.cmake\")\n\n")
    endif()
    if(TARGET loom-runs)
        set(LOOM_SESSION_TOOLS_INSTALLED TRUE)
    else()
        set(LOOM_SESSION_TOOLS_INSTALLED FALSE)
    endif()
    configure_package_config_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/loomConfig.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/loomConfig.cmake
        INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/loom
        PATH_VARS LOOM_HOST_INSTALL_DIR LOOM_SESSION_INSTALL_DIR LOOM_LANGUAGES_INSTALL_DIR)

    write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/loomConfigVersion.cmake
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion)

    # loom-weave.cmake rides along verbatim -- the SAME file the build tree included
    # above, not a generated copy of it, so the stranger's contract and the house's
    # cannot drift apart. loomConfig.cmake includes it from beside itself.
    install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/loomConfig.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/loomConfigVersion.cmake
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/loom-weave.cmake
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/loom)
    # Beside it, what the contract links into every MinGW-w64 weave.
    if(MINGW)
        install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/cmake/loom-weave-tls-return.cpp
                DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/loom)
    endif()
    # A package whose kernel hosts modules builds them too: loom_wasm_weave() and the glue, verbatim
    # beside loom-weave.cmake, and the core and switchboard sources every module compiles, with the
    # private headers they include, under the data directory as their own tree's `src/`.
    if(LOOM_ENABLE_WASM)
        install(FILES
            ${CMAKE_CURRENT_SOURCE_DIR}/cmake/loom-wasm.cmake
            ${CMAKE_CURRENT_SOURCE_DIR}/cmake/loom-wasm-glue.cpp
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/loom)
        foreach(_source IN LISTS _LOOM_WASM_CORE)
            get_filename_component(_source_dir "${_source}" DIRECTORY)
            install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/${_source}
                    DESTINATION ${LOOM_WASM_SOURCE_DIR}/${_source_dir})
        endforeach()
        install(DIRECTORY src/detail/ DESTINATION ${LOOM_WASM_SOURCE_DIR}/src/detail
                FILES_MATCHING PATTERN "*.hpp")
    endif()
endif()
