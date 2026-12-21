# Dynamic weaves

The same weave class, loaded from a shared library at runtime — a stranger's
code, indistinguishable on the bus once admitted.

## What loading it in-process means

For a shared library, `Kernel::load` is the platform's loader (`dlopen`, or `LoadLibrary` on
Windows); a WebAssembly module goes to the box instead, below. **The library's native code runs
inside the host process's own address space, and nothing on this page changes that.** It
shares the heap, the stack, the loader's namespace and every mapping the host
holds; it can read and write host memory directly, without sending a message.

Admission, schema validation and capability routing do **not** create memory
isolation for that code. They are the same mechanisms whether a weave is
native or loaded, and they govern the *bus* — which is a different boundary
from the *process*:

```text
bus authority             what a weave may SAY, to whom.
                          Mediated by Zen: the grant is checked at delivery,
                          the sender is stamped from the connection, and the
                          gate admits the bytes. A loaded weave gets exactly
                          what a native one gets, and no more.

process-memory authority  what native code may TOUCH.
                          Inherent in executing native code in-process. Zen
                          imposes nothing here, and there is nothing it could
                          impose: an in-process library that wants host memory
                          simply reads it.
```

So: **an ordinary in-process dynamic weave is trusted at the process-memory
level.** `Kernel::containment_note()` says so in one line —
*"in-process; trusted; no OS sandbox"*. Its *bus* authority is whatever the
host's admission policy grants it, and there is no default
([below](#load-it)). Load artifacts you would run as your own code.

Running a stranger's artifact under an OS boundary instead is a **different
mechanism with a different threat model**: the out-of-process host
(`IsolationHost` → `zen-weave-host`), where the projection is the syscall
boundary rather than the message boundary — namespaces, a cgroup leaf, an
authored exec boundary, positively re-confirmed
([capabilities](../reference/capabilities.md#os-containment-out-of-process-linuxwsl)).
That tier is **abuse, not escape**: it stops buggy or greedy code, and it is
not a claim that hostile code cannot break out. Neither tier is a place to run
an artifact you actively distrust. A weave built as a WebAssembly module runs in
a box, whose tier is its own and says how far it goes
([capabilities](../reference/capabilities.md#the-box-a-weave-built-as-a-webassembly-module)).

## Export it

In the library source, after the class from
[writing a weave](writing-a-weave.md):

```cpp
#include <zen/kernel/export.hpp>
ZEN_EXPORT_WEAVE(Responder)   // writes the whole C-ABI descriptor for you
```

A weave written in another language writes the same descriptor by hand, and reads, writes and
checks every value through [the C door](../reference/c-door.md), Loom's core from C: the host
cannot tell the two apart, and holds both to one gate. [`languages/`](../../languages/README.md)
holds each language's support, Odin's first, and a demo of weaves in several languages on one bus.

## Build it

A weave is a shared library linking `loom::switchboard` and `loom::core` — the
kernel is the *host's* dependency, not yours. Hand the target to Loom's weave
build contract and it applies whatever this platform and compiler require for
`dlclose` to genuinely end that image's static lifetime and, on Windows, for the
image to carry its own C++ runtime ([KERN-05](../laws/kernel-laws.md)):

```cmake
find_package(loom REQUIRED)

add_library(my-weave SHARED my_weave.cpp)
target_link_libraries(my-weave PRIVATE loom::core loom::switchboard)
loom_weave_build_contract(my-weave)   # <- the one line that is not yours to skip
```

You do not need to know which compiler option that is, and you should not spell
one yourself. On ELF/GNU it stops your vague-linkage statics — every
`schema_of<T>()` the authoring path instantiates for your shapes — from being
emitted `STB_GNU_UNIQUE`, a binding glibc resolves through a process-wide table
that ignores `RTLD_LOCAL` and outlives `dlclose`. Skip it and the second library
sharing your vocabulary header silently reads the first one's destroyed statics;
`dlclose` returns success and `kernel.unload()` returns true while it happens.
Clang on ELF emits no such binding: the function applies no flag, and refuses
the weave if a probe object shows one.
On PE-COFF there is no unique binding; there the function links your weave's C++
runtime into it instead (`-static` under MinGW-w64, the static runtime on the
MSVC ABI), so it loads on a machine that holds only Windows and runs with its own
runtime whatever the host holds ([the contract](../reference/kernel.md#the-weave-build-contract)).
On MSVC that is the runtime your whole project builds with: `find_package(loom)`
makes it your default. Under MinGW-w64 it also compiles one file of Loom's into
your weave, which gives back, when the weave unloads, the Windows indexes and
the memory its copy of the runtime took, so a host may reload it any number of
times; and it refuses, in words, a toolchain no reload was measured on.

The contract covers a **compilation**, not a file: every translation unit inside
the image needs it. Every static library the package installs for a weave to link
already carries it (`loom::core`, `loom::switchboard`, `loom::terminal`,
`loom::history`, `loom::bridge`, `loom::host-policy`), so linking them costs you
nothing extra — but a static library of your own that you link into a weave is
yours to hand over too.

**Building without CMake?** Reproduce the equivalent non-unique symbol semantics
for your toolchain yourself, and then verify the artifact rather than trusting
the flag: `nm -D --defined-only my-weave.so | grep ' u '` must print nothing. On
Windows link the runtime in, and check that `objdump -p my-weave.dll` (MinGW-w64)
or `dumpbin /dependents my-weave.dll` (MSVC) names no `libstdc++`, `libgcc_s`,
`libwinpthread`, `VCRUNTIME` or `MSVCP` library. Under MinGW-w64 also compile the
package's `lib/cmake/loom/loom-weave-tls-return.cpp` into the weave and link with
`-Wl,--wrap=__imp_TlsAlloc,--wrap=__imp_TlsFree,--wrap=__imp_FlsAlloc,--wrap=__imp_FlsFree`;
`objdump -t my-weave.dll` then lists `__wrap___imp_TlsAlloc` and its three
siblings.
On **MSVC** you additionally have to pass `/Zc:preprocessor` yourself — Loom's
public shape macros are C++20 `__VA_OPT__` and the default traditional
preprocessor mis-expands them. The supported CMake targets apply it for you;
this is the one thing the package cannot hand a consumer who never links it.

These are two different laws and they do not travel together. The build
contract is about a **loadable image** — its static lifetime on ELF/GNU, its own
runtime on Windows — and reaches the target you hand it
(`loom_weave_build_contract`, which you call). The preprocessor requirement is
about **compiling Loom's public headers at all**, is MSVC-only, and binds every
consumer of `ZEN_SHAPE` whether or not they ever build a weave — which is why it
rides `loom::core` and arrives on its own.

**What an image promises** is three things, and a host relies on nothing else:
the content id of every shape it declares, the manifest its descriptor writes,
and `zen_weave_abi` with the descriptor it returns. A host reaches the image
through `zen_weave_abi` alone. On ELF the image exports other symbols too:
built at default visibility, it makes visible each inline function and template
instance from Loom's headers that it compiles out of line, such as a shape's
`zen_fields`, under names the compiler chooses. Those are not part of what it
promises. A new Loom may
rename, add or remove them while every shape, manifest and descriptor stays
the same, so neither a host nor another image links to them.

## Load it

Through the kernel's **control door**, not around it. `Kernel::load` alone
opens the library, registers the weave and binds its role — and tells the weave
nothing. The door (`zen/kernel/control.hpp`) is the ordinary message participant
that sits on the kernel's operations, and it is the one thing that announces
`zen.Activated` to a freshly loaded weave ([LIFE-01](../laws/lifecycle-laws.md)),
so a weave loaded by a bare `Kernel::load` is registered and never activated.

**Decide what it may do first.** A `Kernel` admits nothing until a host installs an
admission policy, and the policy is what mints a loaded artifact's baseline — there is
no default grant ([admitting a loaded
artifact](../reference/capabilities.md#admitting-a-loaded-artifact)). A host whose
artifacts are all its own build output can say so in one named line; anything reading a
person's configuration writes a real policy. If you just want to run a weave without
writing a host at all, `loom-host` already is one: [from nothing to a running
weave](running-loom.md).

```cpp
#include <zen/kernel/admission.hpp>
#include <zen/kernel/control.hpp>

loom::Switchboard bus;
// This host trusts what it loads, and says so by name rather than by omission.
loom::Kernel kernel(bus, loom::trust_every_artifact("my own build output"));
const loom::WeaveId control = loom::mount_control(kernel, bus);

// The host holds root: Switchboard::send is ungated. A weave that loads on the
// host's behalf holds load_capability(control) in its grant instead.
bus.send(control, loom::Message(loom::to_value(
    loom::LoadLibrary{"responder-v1", path, {"responder"}})));   // roles: none, one, or a set
bus.drain_until_idle();

if (!kernel.is_loaded("responder-v1")) { /* the door answered zen.Refused with the loader's words */ }
bus.send_to_role("responder", loom::Message(loom::to_value(Ping{1})));
bus.drain_until_idle();
```

The door answers every operation — `zen.Result{weave id}` or `zen.Refused{why}`
— to the message's `reply_to`, else to its bus-stamped sender. A host-injected
send has neither, so the host above reads the outcome from the kernel; a
participant that drives the door hears the answer, and the Weave Manager
(`zen/kernel/manager.hpp`) is one that does. The activation is the door's fact,
not the Manager's: suite `manager` (`tests/test_manager.cpp`) pins that a
participant holding exactly `load_capability` loads with no Manager in the path,
and exactly one activation is delivered, stamped from the door.

**On Windows, decide about the loader's dialogs too.** When Windows refuses an image,
it may show a system dialog and keep the load waiting until somebody closes it. Whether
it may is your host's choice, made in its error mode, and Loom makes no such choice for
you. A host that runs unattended, with nobody to close a dialog, sets
`SEM_FAILCRITICALERRORS` before it loads anything, keeping the flags already set, and
then reads the refusal as above:

```cpp
#if defined(_WIN32)
#include <windows.h>
// Nobody is here to close a dialog: a refused image comes back as a refusal in words.
::SetErrorMode(::GetErrorMode() | SEM_FAILCRITICALERRORS);
#endif
```

The flag changes whether a person is asked before the load fails, not what the
refusal says. `SetErrorMode` sets it for the whole process; a host that wants it only
where the loads run uses `SetThreadErrorMode` on that thread instead
([opening a weave on Windows](../reference/kernel.md#opening-a-weave-on-windows)).

Everything the library emits crosses as **bytes** and is re-admitted through
the one gate host-side ([KERN-01](../laws/kernel-laws.md)) — a malformed
message from a library is refused, never routed. Schemas agree across the seam
by content-id, so both sides compile the same `ZEN_SHAPE` header or they do
not talk.

## Live evolution

- `kernel.reload_from(name, new_path)` — hot-reload behind the same id:
  refused before the incumbent is touched unless the contract matches exactly.
- Replacing a *role-holding service* with a **different** contract, verified
  first, with no gap: that is [replacing a service](replacing-a-service.md).
- `kernel.unload(name)` / `unload_role(role)` — teardown, exact-once by
  construction.

## What is different from native (and what is not)

Answers work identically — a dynamic `mail.answer()` succeeds or is refused
*with the weave told* ([ANS-06](../laws/answer-authority-laws.md)). Role
authorship works identically too (since ABI v5): `mail.as_role(...)`
requests, the host verifies the membership at that moment, and incoming
`mail.authored_from_role(...)` reads the same stamped fact a native recipient
reads ([MSG-07](../laws/messaging-laws.md#msg-07--role-authorship-is-explicit)).
ABI v7 returns the real attempt ticket for directed and role-addressed sends,
including role authorship. Explicitly accepting `zen.DispatchRefused` v1 opts
into the same authenticated later refusal a native sender can receive. Check
`mail.dispatch_refused()` and match the attempt, not correlation alone. A malformed
seam value or refused role authorship returns an invalid ticket immediately.
The [contract](../reference/messaging.md#sender-visible-dispatch-refusal) distinguishes
those boundaries from later dispatch and from unanswered delivery. Isolated
children cannot request this attestation; their manifest is refused.
Since ABI v9 a loaded weave's declared `Emit<...>` crosses the seam by
definition, in the manifest, and is claimed at load beside its doors, so a
shape you emit under a name some acceptor spells differently is a refused load
with the shape named, exactly as it is a refused mount natively — and, exactly
as natively, declaring it grants nothing
([decision](../decisions/declared-vocabulary-is-agreed-at-admission.md)).

Platforms: Linux is the reference, including under WSL; the opt-in Windows
backend is development-only and says so ([reference/kernel](../reference/kernel.md)).
On Windows a library your weave needs goes beside it: the loader looks there and in
the system, never in the current folder or on `PATH`, and a refusal names the library
it could not find ([opening a weave on Windows](../reference/kernel.md#opening-a-weave-on-windows)).

## Deeper

Reference: [kernel](../reference/kernel.md) ·
[dynamic-abi](../reference/dynamic-abi.md) (current: **v<!-- value ZEN_ABI_VERSION -->17<!-- /value -->**) ·
[capabilities](../reference/capabilities.md#the-grant-in-process) (the
in-process trust statement above, in its own reference). Real artifacts to
crib:
`tests/weavelib/` (e.g. `versioned_service.cpp`, `role_worker.cpp`).
