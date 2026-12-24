# Kernel — reference

Dynamic weaves: loading native libraries as bus participants across a true C
ABI. Laws: [KERN-01..06](../laws/kernel-laws.md). ABI detail:
[dynamic-abi](dynamic-abi.md). Guide:
[dynamic-weaves](../guides/dynamic-weaves.md).

## Loading

`Kernel::load(name, path[, role | roles])` — open the library, fetch and version-check
the descriptor, construct the instance, reconstruct its manifest (`zen.Manifest`
v5: the nested components it `referenced`, its accept-set, its state schema, its
optional `requests`, `claims` and `emits`, all crossing as gated values and all
claimed through the agreement wall — a divergent or self-contradictory
declaration is a refused load, with the shape named), register a **host
adapter** on the bus (bound to the roles named, all or none:
[MSG-13](../laws/messaging-laws.md#msg-13--a-weave-answers-to-the-set-of-roles-it-was-bound-to)).
The admission policy is asked about the whole set. The adapter *is* a `Weave`;
on the bus a loaded weave is indistinguishable from a native one, declaring the
same four lists a native one declares. Grants: the admission policy's verdict,
or the grant a four-argument `load` named at its call site
([admitting a loaded artifact](capabilities.md#admitting-a-loaded-artifact));
nothing in the manifest becomes authority.

`load_candidate(name, path, coordinator)` — the ordinary load **then the
seal**: every artifact-level refusal happens before the live world is touched,
and the artifact that prepared is the artifact that goes live
([PR-01](../laws/replacement-laws.md)).

## Unloading and lifetime

`unload(name)` / `unload_role(role)` (selects the **live** holder, and so
releases every role it holds) / destruction of the Kernel unload everything it
still holds. `release_role(role)` lets the live holder leave that one role and
keeps it loaded, with its other roles. The lifetime chain
is exact-once by construction ([KERN-02](../laws/kernel-laws.md)): the record
and the adapter share the `LoadedLibrary`; the adapter's destructor destroys
the instance and releases its share — so a candidate discarded deep inside a
transaction releases its artifact with no Kernel call. An adapter a host keeps
after `unregister_weave` is detached (`ArtifactStatus::Unregistered`), reaps
nothing, holds its library mapped.

`ArtifactStatus`: `NotLoaded / Live / Sealed / Dead / Unregistered` —
aliveness outranks the seal (a dead sealed candidate reports `Dead`).

## Reload

`reload_from(name, new_path)` — validate-then-commit hot reload behind the
stable id: snapshot host-side, open and reconstruct the candidate, require an
**exact accepted-contract match** (order-independent `(name, version,
content_id)` set) and state-schema compatibility, refuse before touching the
incumbent otherwise, then rebind and `swap_state`. Evolving a contract is
replacement's business, never reload's. The construction layer's substrate
doors are part of every woven weave's accept-set, so an image built against
headers with another set of them carries another accepted contract: it does
not reload into, or from, one built against these, and is replaced instead.

### The file a path names

`load`, `load_candidate` and `reload_from` open **the file at the path as it is now**. The
platform's loader keeps one image for a path: asked for a path it already holds, it hands that
image back, whatever file is there since. A weave rebuilt where it was built and reloaded from
there would be the old code again under a reload that says it took the new, so the kernel never
takes an image it still has open for a file written at its path since.

On POSIX, an image the kernel opened by a path stands for that path only while the file there is
the one seen at its open: the same device, number, size and times. Any other file there (a
linker's new output, a copy written over the old one) is opened from **a private copy**. The
copy is written beside the library, where the libraries the weave names relative to itself still
resolve, under a name that opens with a dot, created new and readable by its owner alone. It is
removed as soon as the image is mapped, so nothing is left beside the library, and an image
opened this way has no file of its own after that: a tool that reads an image's symbols from its
file is given the library at the path instead.

An image the process holds by other means, a library the host linked or opened itself, is the
host's own. A load from its path shares that image, as the loader does and as a host that opens
a weave's library beside the kernel counts on, and from that load on it counts as opened by the
kernel from the file there at that moment. An image opened from a private copy is shared with
no one: the path goes on naming the build the host holds, and names the file there once that
build is closed. A host that must share one image with the kernel across a rebuild reloads the
rebuild from a path the loader does not hold.

A host may also close its share once the kernel's weave is unloaded, and open the library again
after a rebuild. That is a new image and the host's own, so a load from the path shares it, though
the platform's loader may give it the old image's address. On Linux the kernel tells the two apart
by what the loader has loaded and unloaded since, and by which file the image is mapped from. A
share the host never closed is still told from a rebuild, whatever else the host loads and unloads.
The kernel holds nothing open to know this: an image the host and the kernel have both closed is
unloaded.

Three states remain where the kernel does not know which build the host's image is:

- **The host opened the library before a rebuild, and the kernel meets it for the first time
  after.** The host's image is shared, and the weave answers as the old build. A host that opens a
  weave's library beside the kernel counts on one image, so an image the kernel has no record of
  is never opened twice. The same holds for an image the host opened again after the kernel knew
  its last one, unless the platform's loader gave it that one's address: the kernel then asks
  which file it is mapped from, and opens the rebuild from a private copy.
- **The file was written over in place while only the host held it, and the host has both loaded
  and unloaded other libraries since.** This reads as a library closed, rebuilt and opened again,
  and is shared as one. The host's image is mapped from that file, so it already holds some of the
  new bytes. A build that writes a new file under the old name, as a linker does, is never met
  this way.
- **The process cannot read its table of mappings (`/proc/self/maps`), or the platform is not
  Linux.** A host that closed the library and opened its rebuild holds one image and the kernel
  opens another, from a private copy. The kernel errs this way because the other way would answer
  `ok` over the old code.

Where the copy cannot be made, as in a folder the host cannot write, the open is refused after
`open failed: `, naming the library, the file that failed and the system's reason, and a copy
that cannot be removed is refused the same way. A refused reload leaves the incumbent as it
was. A name with no folder in it names no file, and the loader searches for it as it always
has.

On Windows there is no private copy, since a copy loaded in the library's place could not be
removed while it is loaded. A path whose held module was mapped from another file than the one
there now is refused instead ([opening a weave on Windows](#opening-a-weave-on-windows)).

## Handing a weave to another kernel

One weave goes from this Kernel to another Kernel in the same process, which hosts its own
Switchboard: to that one Kernel, once, and whole. It goes as a **move**, the live instance itself,
or as a **copy**, a new instance of the same image made from its state, which leaves the original
running. Three calls make it, each between turns: none is made while either Kernel's bus is
dispatching, so no weave leaves from under its own handler, and one thread drives both
([KERN-06](../laws/kernel-laws.md#kern-06--a-weave-is-handed-to-one-offer-once)).

```cpp
loom::AdoptionOffer offer = target.offer_adoption();         // 1. the target offers
loom::Released out;
std::string why;
if (!giver.release("counter", offer, &out, &why)) { /* why */ } // 2. the giver releases to it
loom::LoadResult lr = target.adopt(std::move(out));          // 3. the target takes it, once
```

1. **The offer.** `offer_adoption()` names the target's `identity()`, a number no other Kernel of
   this copy of Loom has had or will have, and 32 hexadecimal digits from the operating system's
   random source, which the target alone remembers. The giver is handed this value and no more.
   At most `Kernel::kMaxOpenOffers` offers are open at once; past it, or when the random source
   gives nothing, the offer comes back empty (`valid()` false). `withdraw_offer(offer)` closes
   one nothing adopted.
2. **The release.** `release(name, offer, &out, &why)` for a move and `copy(name, offer, &out,
   &why)` for a copy make a `loom::Released`: move-only, so there is one of it, naming the giver,
   the weave as the giver's bus knows it now (its id, life and incarnation), the offer and the
   kind. It holds the offer for itself, so a second release to it is refused. Releasing changes
   nothing on the giver's bus: the weave goes on serving there until it is adopted, and a release
   dropped unadopted frees its offer.
3. **The adoption.** `adopt(std::move(out))` takes what was released to an offer of this
   Kernel's and spends the offer. A refusal changes nothing on either bus and leaves `out` as it
   was, so the target may try again once the cause is gone; a success leaves `out` empty.

Each refusal is in words, and changes nothing:

| Call | Refused when |
|---|---|
| `release`, `copy` | this Kernel's bus is dispatching; no live, unsealed weave is loaded as `name`; the offer is this Kernel's own; no Kernel of this copy of Loom made it; it is not open there, being a guessed number, withdrawn or spent; a weave is already released to it |
| `adopt` | the release is empty (moved from, already adopted, or never made); its offer is another Kernel's, which the refusal names with this one; the offer is no longer open here; either Kernel's bus is dispatching; the giver is gone, shares this bus, or no longer runs the weave it released as it was then (unloaded, reloaded, revived or sealed since); a weave is loaded here as its name; one of its roles is held here; this Kernel's admission policy refuses it at either stage, as it would a load |
| `adopt`, a move | the image at the weave's path is not the code it runs ("its code is elsewhere", a file rebuilt there opened from a private copy on POSIX), or Windows refuses to open the path ([opening a weave on Windows](#opening-a-weave-on-windows)); the bus refuses to register it |
| `adopt`, a copy | the original's state cannot be read; the load of the image refuses; this Kernel's gate refuses the original's state |

**A move** opens the image at the weave's path here, which is the image already in the process,
and checks that its table points at the very code the giver's points at. The manifest is read
from the instance, the admission policy is asked at both stages as for a load
(`AdmissionKind::Load`), and the instance is mounted at the roles it held under the grant this
Kernel's policy gives: nothing the giver granted comes with it. It is registered here before it
leaves the giver's bus, so a refusal of its registration leaves it the giver's. Everything the
instance holds comes with it, what its state shape names and what it does not, and so does the
value it was made with (`made_with`).

**A copy** is a load of the same image under the same name and roles, made with the value the
original was made with and revived from the original's snapshot through this Kernel's gate
(`Switchboard::swap_state`). A copy is what a restart from that state would bring back, so it
carries what the state shape names: a weave that keeps something outside its state shape moves
whole and copies without it. The original runs on, and each holds the roles on its own bus.

**What was waiting for it.** Each envelope queued on the giver for the weave goes with a move, in
its order, behind whatever this bus already holds: one addressed to it or to a role it holds, its
copy of each publication, and Loom's notices to it. Here each is the host's send to the weave or
to its role, from no sender and with no reply address, since the giver's ids name nothing here,
and is gated at its delivery against what the weave accepts; Loom's notices to it
(`zen.DispatchRefused`, `zen.AskEnded`) are Loom's again. Its author is asked on the giver,
before it moves, whether it may send it now, as delivery asks, open fields included, since no
delivery here can ask an author left behind: one it may not send, or whose life ended, or that a
sealed candidate wrote, stays on the giver and is refused at its turn as it would have been. On
the giver each moved envelope is decided as refused `NoSuchTarget` in the words "moved to Kernel
N as 'name'", in the journal and on the tap, so a ticket for it says where it went, and the
history keeps the words. For a copy each ordinary waiting envelope is duplicated for the copy the
same way, and the original keeps its own; notices and answers are about the original's own
conversations, and are not duplicated. Moved or duplicated, they are the host's own sends here,
so together they count toward the bounds on the host's waiting speech
(`Switchboard::kMaxPendingPerSender`, with its cells and bytes): one past them is refused
`PendingPerSender` on this bus's tap, though the giver logged it moved. `Kernel::given_away()` on
the giver keeps, for each of the last `Kernel::kMaxGivenAwayKept` hand-overs, the weave's name,
the kind, the adopter's identity and the seqs of those envelopes on the giver's bus, moved or
duplicated, in their order.

**Asks, each ending once**
([ANS-08](../laws/answer-authority-laws.md#ans-08--an-ask-is-told-its-end)). `zen.AskEnded` names
no reason for a move, so it says `RespondentRemoved`, and the giver's journal says "moved".

- An ask waiting for the weave reaches it here as a plain send, with no right to an answer, and
  its asker on the giver is told it ended.
- An answer the weave kept for an asker on the giver ends with its removal there, as on any
  removal (ANS-04). Spending it here is refused: its token names no right of this bus's.
- An ask the weave made, still queued on the giver, kept by a respondent there, or answered with
  the answer still queued, ends for the weave here. The queued answer is decided on the giver as
  "the asker moved to Kernel N as 'name'"; a respondent that spends the kept right later is
  refused `NoSuchTarget` in the same words; the ask still queued is refused at its turn as speech
  of a life that left the bus (MSG-03).
- An ask duplicated for a copy reaches it as a plain send, so only the original can answer its
  asker. A copy revived holding its original's kept-answer token cannot spend it here; the
  original's stays good.

**The word that it came.** On success this bus publishes one `loom::Adopted`
(`zen/kernel/adopted.hpp`, `loom.kernel.Adopted` version 1), from no sender, for whoever accepts
it: the name and roles it holds here, the giver's identity in decimal, and `move` or `copy`. No
weave can say it: from any weave, whatever its grant and nested in an open field too, the bus
refuses it `CapabilityDenied` (`host_only_shape`, `zen/switchboard/transfer.hpp`).

**What stays behind.** On the giver a move ends the weave's participation as a removal does, and
destroys nothing: its role and personal claims end, the answers it kept end, and a prepared
replacement binding it ends. Messages it sent that are still queued there are refused
`SenderLifeEnded` at their turn (MSG-03).

Within one process native code shares one address space: the offer and the checks above keep a
Kernel that uses this API from taking a weave meant for another, and do not stop code that reads
memory, as a grant bounds speech only
([capabilities](capabilities.md#the-grant-in-process)).

### Between two copies of Loom

A program and a library that each link Loom hold two copies of it, which share no object and may be
two versions. A host that replaces its own code while it runs is one: its older core and its newer
one are both there for a moment, and the weaves go from the one's Kernel to the other's. The three
steps are the same, and so is all that is said above, but for how the offer and the release cross:

```cpp
std::string offer = target.offer_adoption().text();            // in the target's copy
// ... the host hands the text to the giver's copy ...
giver.release("counter", loom::AdoptionOffer::from_text(offer), &out, &why);
const ZenHandOver* door = out.between_looms();                 // C, from zen/kernel/hand_over.h
// ... and the pointer to the target's ...
loom::LoadResult lr = target.adopt(door);
```

- **Each copy has a mark**, `Kernel::loom_mark()`, 16 hexadecimal digits from the operating system's
  random source. An offer names its maker's, so a Kernel's identity, which another copy may give
  too, is never mistaken for one here.
- **The door is C** (`zen/kernel/hand_over.h`): a version, its size and three slots, grown as the
  [dynamic ABI](dynamic-abi.md) is. What the release says of the weave crosses as value bytes,
  which the adopter's own gate admits; a door of another version, one that does not reach its slots,
  or one that says what no gate admits is refused before anything changes.
- **Only the offer's maker can open it.** The door shows the SHA-256 of the offer's number, by which
  the maker knows its offer, and never the number. Each slot answers whoever names the number, and
  tells anyone else that the release is to another offer, and nothing of the weave. A Kernel names
  the number only to a door whose digest is of one of its open offers.
- **The giver is asked twice**: as the door is opened, and again as it lets the weave go, when the
  adopter runs it already. A giver that refuses then keeps it as it was, and nothing of it is left
  on the adopter. After it has let go it may end, and its library may close: the weave's own image is
  held by the adopter.
- **The release outlives the adoption.** `Released` keeps the door, and is empty once the weave was
  taken. A copy of Loom cannot ask another whether an offer is open, so a release to one that is not
  is made and refused at its adoption; and of one offer a copy makes one release at a time.
- **What waited for it** crosses as bytes and is admitted by the adopter's gate. An envelope of a
  shape the weave does not accept has nothing to be read by there: it stays on the giver, whose turn
  finds the weave gone. One the adopter's gate refuses all the same is in `Kernel::taken_in()`, in
  the gate's words, since on the giver it is decided as moved.
- **A boxed weave** ([below](#a-weave-built-as-a-webassembly-module)) goes as what its box holds,
  since the box is a store of the copy of Loom that opened it: between two entries that is its
  memory, which crosses byte for byte, and what the host keeps beside it, its last held state and
  the reloads its traps spent. The adopter opens the same module, by its bytes, and has it run on in
  a box of its own; the giver's box ends as it lets the weave go. The adopter's grant bounds the
  memory: more than it gives is refused. Refused too, and copied instead where the host asks for
  that, are a quarantined box and a module that keeps more than its memory from one entry to the
  next: a global its code changes beside the stack pointer, which no module built by
  `loom_wasm_weave` has. A module that changes its own function table is not found out, and has its
  file's table there.
- `Kernel::given_away()` and `loom.kernel.Adopted` say which copy the other Kernel is in: a mark
  beside its identity, and in `Adopted.giver` the mark, a slash and the identity.

An image that carries a Loom and is closed while the process goes on is built under
[the weave's build contract](#the-weave-build-contract), every object in it, as a weave's is, or on
ELF it stays resident and shares static objects with the next one. One with the WebAssembly backend
calls `let_go_of_modules()` before it is closed, or the runtime it made is left behind; and where
Wasmtime is linked into the image itself, as everywhere but under MSVC, the image is linked so that
its code stays mapped (`-z nodelete`), since the threads Wasmtime compiles on never end.

## Role truth

`roles_of` / `query_role` / `weave_id` derive from the Switchboard's live
tables ([KERN-03](../laws/kernel-laws.md)) — there is no kernel-side role
cache to drift, so a role moved by admission or released (no Kernel call
anywhere) is reported correctly at once, including truthfully-unchanged during
`AdmissionPending`. The control door says every role a library holds:
`ListLibraries` answers `name@r1+r2`, and `QueryRole`'s `RoleInfo` carries the
holder's `roles`. It reads the load of version 2, which names one role, as a
set of one, as the Weave Manager reads `zen.LoadWeave` v1.

**`QueryRole` answers at two versions.** Version 1 is a steward's question: its
`RoleInfo` names only a holder this Kernel loaded, and `holder == 0` for a role
held natively, so a swap never converses with a weave it cannot replace.
Version 2 answers whoever holds the role now: its `RoleInfo` v3 names the
holder, mounted natively or loaded, says whether this Kernel loaded it, its
incarnation now, and every shape it declared it emits, in its declared order
(its `Emit<...>`, or a loaded image's manifest); a declared emitter is not a
granted one. `QueryParticipant` answers one participant by its id: whether it
is live now, whether this Kernel loaded it, its life and incarnation, and its
roles. All three read the bus and change nothing, and `query_capability(control)`
grants them without the load capability.

**No question lists the participants; Loom's participants claim does.** A reader
that needs every participant on the bus -- each one's id, roles, whether it is
alive, its life and incarnation, and what it accepts and declares it emits --
reads the Sense claimed as the role `loom.participants`
([reading who is on the bus](capabilities.md#reading-who-is-on-the-bus)). It is
derived from the same live tables at each read
([SENSE-08](../laws/sense-laws.md#sense-08--a-derived-claim-is-made-at-each-read-and-is-never-behind-what-it-is-made-of)),
so it is never behind them, as these answers never are; and it is read inside the
reader's handler, where a question would wait for its answer. `ListLibraries` is
the load capability's and names only this Kernel's libraries, by artifact name;
the bridge's `ListWeaves` is a wire operation for an attached client, not a
question a weave can ask.

## Answers from the control door and the Weave Manager

The control door (`ControlWeave`, `zen/kernel/control.hpp`) answers each operation's asker, the
stamped sender, through the delivery's answer right: an ask to it ends answered, and a plain send
hears the reply it always heard, now with Loom's word that it is the answer. A request whose
`reply_to` names another weave is replied to there in ordinary words, which can attest nothing to
a weave that did not ask; a request from no one with no `reply_to` gets no reply.

The Weave Manager (`zen/kernel/manager.hpp`) forwards a load, a reload or a list to the door and
keeps its asker's answer right while the door works (ANS-02), spending it with the door's result,
so an ask to it ends answered too. A right Loom cannot keep is refused at once, and nothing is
forwarded. Its relay holds at most `kMaxRelayPending` forwards, inside the answers one respondent
may keep; the oldest shed past it lets go of its kept answer, and Loom tells its asker `Released`.
A kept answer ends with the Manager: removed, dead or reloaded, it ends its ask
`RespondentRemoved`, `RespondentDied` or `RespondentReplaced`
([ANS-08](../laws/answer-authority-laws.md#ans-08--an-ask-is-told-its-end);
[bounds](bounds.md#switchboard)). A swap, and the letter's stages, still answer in ordinary
words ([lifecycle](lifecycle.md#graceful-swap--the-other-ceremony-and-when-to-prefer-it)).

## Platforms

Reference platform: Linux, including under WSL (`dlopen`). `LOOM_ENABLE_WINDOWS_KERNEL` is an opt-in
**development/demo** `LoadLibrary` backend with no isolation, truth-pinned at
every surface (`containment_note()`); never a default.

### Opening a weave on Windows

The Windows backend opens a weave by its full path: the path it is given, read in the
program's code page (UTF-8 in every program Loom builds, so a path in any script opens
there; [tools](../guides/tools.md#platform-differences-that-will-actually-bite-you)), and a
relative one completed against the current folder, as the admission policy's read of the
same file completes it. The libraries the weave needs are looked for **beside the weave**,
in the host program's folder, in the system folder and in any folder the host itself added
(`AddDllDirectory`); **never in the current folder and never on `PATH`**. A weave's own
libraries therefore go beside it. A library the process has already loaded is used by its
name, wherever it came from. Loom sets nothing process-wide to arrange this; each load asks
for it.

When Windows refuses a load, the refusal says what it can, after `open failed: `: that no
file is at the path; which library the weave needs is in none of those folders, through
which of its own libraries when it is a library's library; that the file is not a Windows
library, or is one built for another machine; and otherwise Windows' error code with its
own words. The explanation is worked out only after the refusal, from the files the load
looked at, and nothing is read after a load that succeeds.

Before a load one thing is asked, and only of a path Windows already holds a module under:
whether the file there is the file that module was mapped from, by the file's volume and index
and without reading its bytes. Windows hands a held module back for its path whatever is there,
and refuses to write or delete a file a module is mapped from, so a build cannot write its
output over a loaded weave: its linker is refused. Such a library can only be moved aside, and
when another file then stands at its path the load is refused, naming the path and saying to
load the file there from another path
([the file a path names](#the-file-a-path-names)). Where Windows does not say which file a
module was mapped from, the module stands for its path.

Whether a refused image may show the system's error dialog is the host's to decide, not
Loom's. Nothing in Loom sets the process's error mode or a thread's, so a load runs under
the modes the host gave its process and the thread that calls `LoadLibraryExW`. With
`SEM_FAILCRITICALERRORS` set the system shows no dialog for the error and hands it straight
back to the load; without it, Windows may show one, and the load waits until somebody
closes it. The mode decides whether a person is asked before the load fails, not whether it
fails: either way the load returns the same failure, and the refusal above is worked out
from it. A host with nobody to answer a dialog adds the flag before its first load and
keeps the flags it already has: process-wide with `SetErrorMode(GetErrorMode() |
SEM_FAILCRITICALERRORS)`, or for one thread with `SetThreadErrorMode(GetThreadErrorMode() |
SEM_FAILCRITICALERRORS, nullptr)`, on every thread that loads. Loom's own test program sets
it process-wide when it starts, as a host ([loading a
weave](../guides/dynamic-weaves.md#load-it)).

## A weave built as a WebAssembly module

`LOOM_ENABLE_WASM` (off by default; `LOOM_WASMTIME_DIR` names the Wasmtime C API it links,
pinned in [tools](../guides/tools.md#the-webassembly-backends-two-pins)) builds a third kind of
image beside a shared library: a weave compiled as a wasm32 module, run by Wasmtime inside the
host's process (`src/kernel/wasm_box.hpp`). `load`, `load_candidate` and `reload_from` open a
file whose first bytes are WebAssembly's magic as a module and anything else as a library;
the module is driven through the same `ZenWeaveAbi` a library hands the kernel, so the host
adapter, admission (the content id is the `.wasm`'s own), the manifest, `LifecycleAdoption`
and reload are the ones above. A kernel built without the option refuses a module at `open`,
saying it is a WebAssembly module and that `LOOM_ENABLE_WASM` is off; it never hands one to
the platform's loader.

**Building one.** `loom_wasm_weave(<target> OUTPUT <file.wasm> SOURCES ...)`
(`cmake/loom-wasm.cmake`, with the wasi-sdk `LOOM_WASI_SDK` names) compiles the weave's own
sources unchanged, Loom's core and switchboard, and the module glue
(`cmake/loom-wasm-glue.cpp`), which turns the weave's descriptor into exports and the host
table into imports. One module file serves every platform's kernel. A package built with
`LOOM_ENABLE_WASM` carries the function, the glue and the core's sources (under its data
directory, `share/loom/wasm`), so a project outside this repository builds a module against
the installed package alone: `find_package(loom)`, then `if(COMMAND loom_wasm_weave)`, with its
own `LOOM_WASI_SDK`. A package built without the backend defines no such function. The
installed-package witness builds its stranger's weave this way when a wasi-sdk is named
(`tests/package/run.cmake`) and loads it through the same host as the library.

**What a module may import, and what it is answered.** One `zen_host` import per `ZenHostApi`
slot, and the host's byte sink: each checks every span and name the module hands it against
the module's own memory before a byte is read, and traps the instance on one that does not fit.
Outside a delivery every door refuses. The WASI calls wasi-libc makes are answered without
reaching the world: an empty environment and argument list, no clock (`ENOSYS`), no descriptor
and no preopened directory (`EBADF`), standard output and error kept to `kBoxLogBytes` an
entry and said as one line on the host's standard error with every byte outside printable ASCII
spelled out, and `proc_exit` a trap. **Every other import is refused at `open`, named, before
anything of the module is compiled**: the imports are read from the file's own bytes, an import
that is no function is refused whatever its name, and what the compiler then read is judged
again before anything is instantiated. A file past `kBoxMaxModuleBytes` is refused before that,
while it is read. No WASI implementation is linked.

**The version, before the weave is made.** Opening a module makes one throwaway instance —
its static initialisation runs, as a library's does when it is opened — to read the ABI
version its weave was built against; another version is refused at `open`, naming both, before
any slot of the weave runs (KERN-04).

**The grant, at the mount.** A box carries the grant's send and observe rules as any image
does, and its memory from `ResourceLimits`: `memory_bytes`, the backend's default
(`kBoxDefaultMemoryBytes`) when it is 0, and wasm32's own ceiling under `unlimited_memory`. A
box reaches nothing but the host's doors, so a grant giving an OS capability, a filesystem
level other than `None`, or a cpu weight is **refused at the mount, in words naming what it
gave, and never narrowed**; a `pids` ceiling holds, since a box starts no process. The mount
runs after the `Speak` question and before registration; a reload mounts its new image under
the incumbent's baseline grant, which the reload keeps, so a box that cannot carry it refuses
with the incumbent untouched.

**Bounds and supervision.** Each entry into a module may take `kBoxStepsPerEntry` steps
(Wasmtime's fuel), may last `kBoxEntryMilliseconds` on the host's clock, read at every import it
calls, and may write to the host's sinks no more than the box's memory bound; reaching any of
them traps the instance. A function a boxed weave's entry calls runs on that entry's steps and
time, never on its own. A trap during a delivery ends that delivery as `HandlerFailed`; the box
then makes a fresh instance and revives it from the state it held after the last entry that
completed, while the weave's own `LifecyclePolicy::max_reloads` lasts, and never more than
`kBoxMaxReloads` times, and quarantines it after: every slot then fails, and `snapshot` still
says the last good state, so a reload can carry the weave out. A trapped instance's memory is
never read again.
Wasmtime runs with explicit checks rather than signal handlers, so the backend installs no
handler in the host's process.

**Lifetime.** One engine and one linker serve a copy of Loom. A compiled module is shared by
every image opened from the same bytes (their SHA-256), and the last `kBoxModulesKept` stay
compiled after their images close, so unloading a module and loading it again compiles nothing.
`let_go_of_modules()` lets go of them and of the engine when no image or weave holds a module;
nothing else does. Each instance owns one store. `kernel_lifetime_counts()` counts the modules
compiled and the stores opened and closed; a module's open and close count as a library's.

The bounds above are named, not copied: `src/kernel/wasm_box.hpp` owns each value, and
[bounds](bounds.md#a-boxed-weave-loom_enable_wasm) states them.

**What a box says it is.** `Kernel::containment(name)` says one loaded artifact's containment
in one line: a library's is `containment_note()`, and a module's is its box's, read from what
the box imposes on that instance now — the runtime, its memory and whose bound it is, its
steps and its time, the reach it is refused, the reloads its traps have spent or its
quarantine, and the tier's honest scope
([capabilities](capabilities.md#the-box-a-weave-built-as-a-webassembly-module)).

**The demo.** `zen-box-reload` (`tests/box_reload/`, the `box_reload` entry) reloads one live
counter from its native build into its module and back while asks keep arriving, by
`zen.ReloadWeave` as `loom-host` asks it, and offers the two reloads a box refuses; its
transcript says which build gave each answer and how long each reload held the bus:

```text
zen-box-reload <build>/tests/libzen_box_counter.so <build>/wasm/box_counter.wasm \
               <build>/wasm/box_counter_reaching.wasm [--turns <n>] [--asks <n>] [--check]
```

## The weave build contract

`loom_weave_build_contract(<target>)` ships with the package
(`lib/cmake/loom/loom-weave.cmake`, included by `loomConfig.cmake`) and is what
keeps `dlclose` real and, on Windows, a weave's C++ runtime its own
([KERN-05](../laws/kernel-laws.md)). It applies the platform's requirement to
exactly the target handed to it, records the verdict on that target's
`LOOM_WEAVE_BUILD_CONTRACT` property, and refuses a target type that is never
`dlopen`'ed. ELF/GNU is the combination with unique symbol binding; PE-COFF and
Mach-O have none, and the function says so rather than injecting an option a
compiler merely tolerates. Clang on ELF emits no `STB_GNU_UNIQUE` and rejects
`-fno-gnu-unique`. The function compiles a probe whose static is a function
template's local, reads the object with `nm`, applies no flag when that symbol
is not unique, and refuses the target when it is. It is present in kernel-less
packages too — what you
can *author* is not gated on what an install can *host*, which stays
`if(TARGET loom::kernel)`. See [guides/dynamic-weaves](../guides/dynamic-weaves.md)
for the authoring shape.

On Windows the weave carries its own C++ runtime, so whichever runtime the
machine or the host holds never decides which one it runs with, and it loads on
a machine that holds only Windows:

- **MinGW-w64** (GCC, or Clang targeting it): a `SHARED` or `MODULE` weave links
  with `-static`, so libgcc, libstdc++ and the thread library are inside the
  image; the C runtime stays Windows' own. A static library has nothing to
  apply: its runtime is chosen when the image that links it is linked. Every
  library the weave links by `-l` name is taken from its static archive where one
  exists, and one that has only an import library is not found. The function
  first checks that the toolchain can link its runtime statically, and refuses
  the target otherwise.

  A copy of the runtime in the image takes from the process what it never gives
  back: winpthreads, under GCC, a Windows TLS index for its thread record the
  first time the image's code reaches it (a guarded static's first
  initialization, `std::call_once`, `std::thread`, and under emulated TLS a
  throw or a `thread_local`); libc++, under Clang, an FLS index for
  `std::thread`; and libstdc++ its emergency exception pool, about 80 KB. A
  process has 1,088 TLS indexes, so a process that loaded such a weave about a
  thousand times would abort. The weave therefore also links
  `loom-weave-tls-return.cpp`, installed beside `loom-weave.cmake`, with the
  import slots of `TlsAlloc`, `TlsFree`, `FlsAlloc` and `FlsFree` wrapped
  (`--wrap=__imp_...`): it records each index the image takes, and the image's
  first-registered `atexit` handler, which the C runtime runs after the image's
  other handlers, static and `thread_local` destructors, returns every index
  still held and the pool when the image unloads. A process may then load and
  free a weave any number of times; under GCC each reload leaves about 2 KB.

  Only a toolchain a weave's reload has been measured on is accepted: GCC from
  <!-- value LOOM_WEAVE_MINGW_GCC_LEAST -->12.2<!-- /value --> and Clang from
  <!-- value LOOM_WEAVE_MINGW_CLANG_LEAST -->18.1<!-- /value -->, whose linker can
  wrap an import slot (checked by linking the file above). A libstdc++ built
  without the C runtime's `__cxa_thread_atexit` (`_GLIBCXX_HAVE___CXA_THREAD_ATEXIT`
  undefined) registers a `thread_local`'s destructor itself and keeps the image
  loaded while the thread that used it lives, so an unload that reports success
  leaves it in place; it is refused, as is an older compiler, in words naming
  the reason.
- **The MSVC ABI** (MSVC, or a Clang that simulates it): every object is compiled
  for the static runtime (`MultiThreaded`, `MultiThreadedDebug` in Debug). The
  runtime is chosen in each object, and every object of one image must agree, so
  Loom's libraries are built for it and `loom-weave.cmake` makes it the default
  `CMAKE_MSVC_RUNTIME_LIBRARY` of the project that includes it; a project that
  names another runtime is refused at configure, and one whose flags choose a
  runtime by hand (`/MD`, or policy CMP0091 old) is refused by the function.
  The function names that runtime on each weave from whichever directory calls
  it, one inside a project that builds Loom's source with `add_subdirectory`
  among them.

  The static runtime includes the C runtime, so a weave's C stdio is its own: it
  writes to the Windows standard handle it loaded with, and a host's redirect
  through its own C runtime (`_dup2` onto descriptor 1, `freopen`) does not reach
  it once it has loaded. A host that wants a weave's output points the standard
  handle before the weave loads -- `_dup2` onto descriptor 1 does that too, while
  it lasts -- and keeps that handle open until the weave has unloaded, since a
  weave writing to a closed handle writes nowhere, or to whatever reuses it.
- Any other Windows compiler is unclassified: the function warns, applies
  nothing, and the verdict says so.

Each image then has its runtime's state to itself: its own heap where the
runtime keeps one, its own exception machinery. The seam never let an exception
or a C++ object cross ([dynamic ABI](dynamic-abi.md)), and with a runtime in each
image that is a requirement, not a convention.

Why it matters: a weave's shapes instantiate Loom's inline templates, such as
`schema_of<T>()`'s function-local static, with vague linkage. On ELF, GCC built
with `--enable-gnu-unique-object` emits those as `STB_GNU_UNIQUE`, and glibc
resolves such symbols through a program-wide table that ignores `RTLD_LOCAL`,
marks the defining image `NODELETE` and outlives `dlclose`. Unload then reports
success (`dlclose()` returns 0, `unload()` returns true) while the image stays
resident, and the next load of a different library sharing the same vocabulary
binds to the old image's statics. Forgetting the contract is no build error;
this is what it produces. It is a function rather than an interface target
because an interface target's reach is the consumer's to choose (`PUBLIC` would
spread the option downstream), cannot refuse a target type, and cannot fail on a
compiler that cannot express the contract.

Inside **this repo** the call is not optional and not remembered: the
`weave_population` entry derives which of Loom's own artifacts must carry it from
the build graph and names any that left the roll
([POP-05](../laws/population-laws.md)). That is a house rule about Loom's tree —
a consumer's build system is neither enumerated nor required to adopt it.

## Tests

Suite `kernel` (load/unload/reload/candidate/admission lifetimes), `adoption` (a weave handed to
another kernel: the offer, the move and the copy, what waited for it, its asks), `between_looms`
(the same between two copies of Loom in the process, and doors no Loom made), `capabilities`
(the message door), Zengine's lanes as the
stranger-consumer proof. Suite `box` and the `box_reload` entry (the `box` gate,
`LOOM_ENABLE_WASM`): the WebAssembly backend through real modules.
