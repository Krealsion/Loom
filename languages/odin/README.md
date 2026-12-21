# Weaves written in Odin

## Summary

This folder lets you write a weave in [Odin](https://odin-lang.org): a package, `loom/`, that turns
an Odin struct into a Loom shape and an Odin procedure into a weave's handler, and exports the same
C ABI a C++ weave exports. A host on Loom loads an Odin weave beside C++ ones, and they talk.

Every value an Odin weave sends or receives is built, read, serialized and admitted by Loom's own
code, through [the C door](../../docs/reference/c-door.md). The package holds no wire format and no
gate of its own, so an Odin `Ping` and a C++ `Ping` with the same fields are one shape, with one
content id.

After this page you can build Loom's examples written in Odin, run them and their witnesses, and
start a weave of your own. The [guide](docs/guide.md) covers everything a weave can do.

## Sixty seconds of weave, in Odin

```odin
package responder

import loom "path/to/languages/odin/loom" // this folder's package, imported by its path

Ping  :: struct { seq: i64 }
Pong  :: struct { seq: i64 }
Count :: struct { handled: i64 }

on_ping :: proc(count: ^Count, ping: Ping, mail: ^loom.Mail) {
	count.handled += 1
	loom.reply(mail, Pong{seq = ping.seq})
}

@(export)
zen_weave_abi :: proc "c" () -> ^loom.Weave_Abi {
	return loom.export_weave(Count, accepts = {loom.accept(Ping, on_ping)}, emits = {Pong})
}
```

`Ping`, `Pong` and `Count` are shapes, named by their types; the weave accepts `Ping`, may emit
`Pong`, and keeps a `Count` as its state, which its snapshot carries and its revival restores. Its
reply goes to the reply address the `Ping` carried. Built as a shared library, it loads in any Loom
host, and `examples/sixty_seconds/` runs it beside a listener, as Loom's README runs two C++
weaves.

## What you need

- **Odin `dev-2026-12`**, the release this folder is built and tested with. On Windows Odin links
  with the Microsoft linker and the Windows SDK's libraries (Visual Studio's Build Tools); on Linux
  through `clang`, or where there is none through the C compiler the build uses.
- **Loom with its kernel**, built here or installed: on Windows configured with
  `-DLOOM_ENABLE_WINDOWS_KERNEL=ON`.
- **CMake 3.16** or later and a C++20 compiler, for the examples' hosts and the witnesses.

## Build and run

Inside Loom's own build, nothing more: where an Odin compiler is found (`LOOM_ODIN_COMPILER`, or
`odin` on `PATH`), Loom builds this folder and runs its entries with the rest
([languages](../README.md)):

```sh
cmake -S . -B build -DLOOM_ODIN_COMPILER=<path to odin> && cmake --build build
ctest --test-dir build -R "^odin_" --output-on-failure
```

On its own, against an installed Loom, where `find_package(loom)` names this folder as
`${LOOM_LANGUAGES_DIR}/odin`:

```sh
cmake -S <Loom prefix>/share/loom/languages/odin -B build \
    -DCMAKE_PREFIX_PATH=<Loom prefix> -DLOOM_ODIN_COMPILER=<path to odin>
cmake --build build && ctest --test-dir build --output-on-failure
```

The weaves are built into the build's `weaves/` folder, and each example's host takes that folder:

```text
$ build/odin-sixty-seconds build/weaves
responder handled 1, listener handled 1
```

`examples/heartbeat/` is Loom's heartbeat, a weave that dies and revives from its own snapshot,
and `examples/answering/` is Loom's answering example, an answer given at once and an answer
deferred until the oven is hot. Each example's host is a few lines of C++, as Loom's own examples
are hosts; the weaves are Odin. Under the supplied `loom-host` an Odin weave loads from a boot plan
like any other, with no C++ at all.

On Windows the C door's DLL is put beside every weave, where Loom's loader looks for what a weave
needs. A MinGW-w64 Loom installs the door's module definition, and the build makes from it the
import library Odin's linker reads.

## What is here

| | |
|---|---|
| `loom/` | the Odin package a weave imports |
| `examples/` | the sixty seconds, the heartbeat and answering, with their hosts |
| `tests/` | the witnesses: each test weave written once in Odin and once in C++ and held to one standard on one host (`odin_parity`); forged bytes into an Odin weave's slots (`odin_hostile`); the package's mirror of the C ABI held to the headers (`odin_abi_mirror`) |
| `cmake/loom-odin.cmake` | `loom_odin_weave(<name> <folder>)`, which builds an Odin weave against Loom's C door |
| `docs/guide.md` | writing a weave in Odin, all of it |

## Closing summary

An Odin weave is an Odin package that imports `loom/`, exports `zen_weave_abi`, and is built as a
shared library against Loom's C door. You can now build the examples inside Loom or against an
installed one, run them and their witnesses, and start a weave of your own from
`examples/sixty_seconds/`. The [guide](docs/guide.md) is where to look next.
