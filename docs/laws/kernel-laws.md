# Kernel laws (KERN)

Reference: [kernel](../reference/kernel.md) ·
[dynamic-abi](../reference/dynamic-abi.md).

## KERN-01 — Bytes are the boundary currency

LAW — Everything crossing the dynamic-library seam crosses as bytes and is
re-admitted through the one gate host-side before anything routes on it.

MEANS
- no host pointer into library memory, no cross-allocator free
  (`ZenByteSink` ownership);
- a loaded weave's emissions are gated exactly as a native weave's are;
- schemas themselves cross as gated values (the manifest).

DOES NOT MEAN
- that the library is trusted less *semantically* — once admitted, a loaded
  weave is indistinguishable on the bus.

PROVEN BY — `include/zen/kernel/abi.h`, `export.hpp`; suites `kernel`
(malformed-message/snapshot refusals), `capabilities`.

## KERN-02 — One lifetime chain per artifact

LAW — An artifact's instance and library are destroyed/closed exactly once,
whoever unloads in whatever order: the `HostAdapter`'s destructor is the
removal notification, and the shared library handle closes when its last
holder releases.

MEANS
- the Switchboard never calls the Kernel (the dependency is one-directional —
  literally: zero occurrences of "Kernel" in the Switchboard sources);
- a transaction discarding a candidate releases the artifact with no Kernel
  call and no hook;
- the invariant is one-directional: a record never outlives its adapter; an
  adapter a host keeps after unregistration is *detached* — it reaps nothing
  and holds its library mapped (`ArtifactStatus::Unregistered`).

DOES NOT MEAN
- "if and only if" — the converse direction is false and useful.

PROVEN BY — shared `LoadedLibrary`; suite `kernel` (lifetime-delta cases,
namesake-load non-reaping, shutdown exact-once).

## KERN-03 — Role truth is derived, never cached

LAW — Every Kernel role query reads the Switchboard's live table — the same
table routing resolves against. There is no second answer to drift.

MEANS
- a role moved by admission, with no Kernel call anywhere, is reported
  correctly and immediately;
- during a pending admission the Kernel reports the incumbent (truthfully),
  and the candidate only after dispatch;
- Loom's participants claim reads the same tables, made at each read
  (SENSE-08), so a reader of it is told no less and no later than an asker of
  the control door.

DOES NOT MEAN
- that the Kernel has no books at all — artifacts (names, libraries,
  statuses) are its truth; *roles* are the bus's.

PROVEN BY — `roles_of`/`query_role`/`unload_role`/`release_role` all derive;
suite `kernel` (direct-admission visibility, pending-window truth), suite
`manager` (a library loaded into a set of roles, and one of them released),
suite `participants` (the participants claim after a role moves, a weave is
replaced and a participant ends; a loaded one in suite `kernel`).

## KERN-04 — The ABI seam grows, and refuses loudly what it cannot carry

LAW — A host loads an image of any ABI version from `ZEN_ABI_OLDEST` to its own, and refuses,
before calling any slot of the image, one from before `ZEN_ABI_OLDEST`, one newer than itself,
one whose descriptor does not reach its `handle` slot, one built against a larger host table than
the host's, and one whose manifest version the host does not read, naming what the image needs
and what the host has. Every struct that crosses the seam and can grow says its size, and a
reader takes what that size reaches and no more. `include/zen/kernel/abi.h` owns both versions,
rather than a second number maintained in this law.

MEANS
- every change to the header moves `ZEN_ABI_VERSION`, and from `ZEN_ABI_OLDEST` on the number
  says what an image needs, not the one host it loads on: a field or slot is appended, and a
  status, a provenance value or a slot keeps its number and meaning;
- an image built against an earlier header loads on a later host and uses what it knows; a slot
  past its descriptor's size is a NULL slot to the host, and a host door past the host table's
  size is one the image does not call;
- the stale-artifact fixture declares `ZEN_ABI_OLDEST - 1`, so the pin keeps meaning "an image
  from before the tables said their size refuses" at every append; beside it an image truly
  compiled against ABI 12's header, kept with its hash (`tests/abi_kept/`), is refused at load and
  at reload with the incumbent untouched;
- each append owes an image compiled against the previous header, loading and working on the new
  host: the current header is kept for it, byte for byte;
- the manifest's version moves without the tables' number: an image whose manifest the host does
  not read is refused by that version, before `create()`;
- out-of-process children get null capability doors and fail closed rather
  than pretending;
- a weave that refuses its making is refused at load, and at a replacement, in the words it
  wrote, kept to `kMaxMakingWordsBytes`; one that wrote none, as making nothing;
- a weave is made with one value, or none: the value its load names, admitted by the gate against
  the shape the image declares before any of the weave's code runs, and a value, never a door; a
  value the shape does not admit, a value for a weave made with none and none for a weave made
  with one each refuse the load with nothing made.

DOES NOT MEAN
- that a version number is observable *within* one self-consistent build — it
  protects mixed artifacts;
- that a host bridges an image from before `ZEN_ABI_OLDEST`: that image is rebuilt.

PROVEN BY — the descriptor's reading (`zen/kernel/descriptor.hpp`); suite `seam` (a descriptor
read as far as its size, a host door past the table's size never called, each refusal by what an
image needs, the ABI 12 image at load and at reload, an image saying smaller tables loading and
working); suite `kernel` (stale-ABI case, the refused making's cases); suite `box` (a module
refused by its version); suite `isolation` (an isolated weave whose making is refused, and one
made with its value); suite `creation` (the value through each door, its refusals, a reload and a
candidate, the v13 image made with none).

## KERN-05 — A weave's statics live and die with it, and its C++ runtime is its own

LAW — A weave built through Loom's supported path receives, automatically, the
platform's requirement for `dlclose` to actually end that image's static
lifetime, and, on Windows, its own C++ runtime, whichever Windows compiler built
it: what runs it is the image itself, never whichever runtime the machine or the
process happens to hold. Both are Loom's to state and apply, never the author's
to remember.

MEANS
- `loom_weave_build_contract(<target>)` is exported with the package and is the
  whole supported path; a consumer never spells a compiler or linker option for
  this;
- it covers a **compilation**, not a file — every static library the package
  installs for a weave to link is built under it too: `loom::core`,
  `loom::switchboard`, `loom::terminal`, `loom::history`, `loom::bridge` and
  `loom::host-policy`, because one unique symbol anywhere in the image marks the
  whole image `NODELETE`, and on the MSVC ABI every object of one image is
  compiled for one runtime;
- it reaches exactly the target handed to it: a host executable, or any other
  consumer that merely links Loom, is untouched;
- the platform predicate is semantic. ELF/GNU needs the unique-binding option.
  Clang on ELF emits no `STB_GNU_UNIQUE` and rejects that option: the function
  reads a probe object and applies nothing when the probe has no unique symbol,
  and refuses the target when it has one. PE-COFF and Mach-O have no such binding
  and never receive the option, notwithstanding that MinGW GCC accepts its spelling.
  On PE-COFF the image carries its C++
  runtime instead: under MinGW-w64 (GCC, or Clang targeting it) a `SHARED` or
  `MODULE` weave links it in (`-static`), and on the MSVC ABI every object of
  the image is compiled for the static runtime (`MSVC_RUNTIME_LIBRARY`);
- a runtime the image carries is the image's to give back: under MinGW-w64 a
  copy of the runtime takes Windows TLS and FLS indexes, of which a process has
  1,088 and 4,080, and libstdc++ its emergency exception pool, and returns
  neither, so the weave also links what returns them when it unloads
  (`loom-weave-tls-return.cpp`, beside `loom-weave.cmake`), and a process may
  load and free it any number of times;
- under MinGW-w64 only a toolchain a weave's reload was measured on is accepted:
  GCC from <!-- value LOOM_WEAVE_MINGW_GCC_LEAST -->12.2<!-- /value --> and Clang from
  <!-- value LOOM_WEAVE_MINGW_CLANG_LEAST -->18.1<!-- /value -->, a libstdc++ that registers a
  `thread_local`'s destructor through the C runtime's `__cxa_thread_atexit`, and
  a linker that can wrap an import slot; any other is refused in words;
- on the MSVC ABI that runtime is chosen in each object as it is compiled, so
  Loom's libraries are built for the static runtime, and `loom-weave.cmake` makes
  it the default of the project that includes it (Loom's own build, a project's
  `find_package(loom)`, or the project Loom is built inside) and refuses in
  words a project that names another. That is the package's requirement of an
  image that links its libraries, as its build configuration is, not the contract
  reaching a host;
- the verdict is recorded on the target (`LOOM_WEAVE_BUILD_CONTRACT`), and a
  compiler that cannot express the contract is refused, not assumed.

DOES NOT MEAN
- that a `dlopen`'ed weave is isolated, sandboxed, or trusted — the threat tier
  is unchanged and `RTLD_LOCAL` was never containment;
- that every shared library in the process is reload-safe;
- that every `dlclose` hazard is solved: a weave leaving a callback, an
  `atexit` handler, or a thread behind is still its author's problem;
- that Loom reaches a build system that never calls it. It defines a correct
  path; it is not a cage. The uncontracted twin in `tests/` exists to keep that
  boundary visible;
- that anything is checked at load time. Nothing inspects a loaded artifact's
  symbols or imports — this is a build contract, and only a build contract;
- that a program carries its runtime: under MinGW-w64 a host executable keeps
  linking its toolchain's runtime library, and finds it beside itself or on
  `PATH`;
- that a host's C stdio reaches a weave under the MSVC ABI. There the C runtime
  is part of what the image carries, so a weave's stdio is its own: a host's
  redirect through its own C runtime (`_dup2`, `freopen`) does not reach a loaded
  weave, which writes to the Windows standard handle it loaded with. A host that
  wants a weave's output points that handle before the weave loads, and keeps it
  open while the weave lives. Under MinGW-w64 the C runtime stays Windows' own,
  shared by every image;
- that anything C++ may cross the seam. Nothing ever could (`abi.h`), and with a
  runtime in each image, an exception or an object crossing it would meet a
  different runtime on the other side: every host callback answers what stopped
  it as a status, and every byte sink records a write it could not hold.

PROVEN BY — `cmake/loom-weave.cmake`; CTest entry `weave_contract` (reads the
built artifacts, the symbol tables with `nm` on ELF and each Windows image's
imports with objdump or the MSVC linker, over a roll of contracted targets
derived from the function itself, with a deliberately uncontracted twin as the
control, and under MinGW-w64 each image's symbol table for the wrapped import
slots that return its runtime's indexes); CTest entry `weave_reload` (Windows: a
contracted weave whose runtime is reached by a throw, a guarded static,
`std::call_once`, a `thread_local` with a destructor and a thread, loaded and
freed more times than a process has TLS indexes, every index back and each free
a real unload); the installed-package witness (a weave built against the
installed package imports no C++ runtime library on Windows, and under MinGW-w64
carries what returns its indexes); CTest entry `weave_contract_subdirectory` (a
project that builds Loom's source inside its own with `add_subdirectory` builds a
weave through the function called from its own directory, and on the MSVC ABI that
weave names the runtime Loom's libraries name); suite `dispatch_loaded` (a host door that
cannot carry out a request, or whose observer throws, answers refused and the
loaded handler runs to its end; a byte sink that cannot hold a write refuses the
load in the host's words); CTest
entry `weave_population` (that the artifacts which must be on that roll are on
it — a separate, build-graph-derived expectation, [POP-05](population-laws.md);
without it, a fixture that stopped calling the function would simply leave the roll
and nothing would say so); suite `kernel` (a contracted image releases and
each load gets a fresh lifetime; the uncontracted one stays resident while
`dlclose` reports success — the loader's bookkeeping, which is *not* what
notices a fixture losing the contract).

## KERN-06 — A weave is handed to one offer, once

LAW — A weave leaves one Kernel for another in the same process only to an offer that other
Kernel made, and only that Kernel adopts it, once, between turns: whole, holding its roles there,
with the envelopes that waited for it delivered there in their order and each of its asks ended
once, or not at all, the giver keeping it as it was. What it may say there is the adopter's
admission policy's to decide.

MEANS
- an offer names its maker and a number from the operating system's random source that only
  its maker holds; one release holds it, one adoption spends it, and withdrawing it, or its maker
  going, closes it;
- another Kernel, a second release to the offer, a guessed number, a withdrawn or spent offer, a
  gone maker and a moved-from release are each refused in words, changing nothing;
- a move registers the instance on the adopter before it leaves the giver, so a refusal, a role
  held there among them, leaves the weave, its roles and the envelopes waiting for it the giver's;
- what waited for it goes with a move in its order, each envelope decided on the giver as moved
  and where; one whose author could not send it now stays, refused there as it would have been;
  a copy is given each ordinary one, and the original keeps its own;
- an ask waiting for it ends for its asker on the giver; an ask it made ends for it on the
  adopter; a right kept for it and spent later is refused in words that say where it went; a
  copy cannot spend its original's kept answer;
- a copy is a new instance of the same image, revived from the original's state through the
  adopter's gate;
- the adopter's bus publishes one `loom.kernel.Adopted`, from the host, which no weave can say;
- nothing is released or adopted while either bus is dispatching, so no weave leaves from under
  its own handler (LIFE-06);
- all of this holds between Kernels of two copies of Loom in the process: the release crosses by a
  C door that answers only to the offer's number, which it does not show, and what it says is
  admitted by the adopter's gate. A boxed weave goes there as its box's memory, byte for byte, into
  a box the adopter opened from the same module's bytes, within the memory the adopter grants.

DOES NOT MEAN
- that the giver's grant comes with it: its baseline on the adopter is the adopter's policy's, at
  both stages (GATE-05);
- that a copy carries what its state shape does not name: a copy is what a restart from that
  state brings back;
- that a weave crosses a process, or takes the weaves it depends on with it;
- that `zen.AskEnded` names a move: it says `RespondentRemoved`, and the giver's journal says
  "moved";
- that what the weave sent and was still queued on the giver is delivered: it is refused there as
  speech of a life that left the bus (MSG-03);
- that an offer keeps in-process native code out: the process is one address space, and the
  offer keeps out a Kernel that uses the API, as a grant bounds speech only.

PROVEN BY — `Kernel::offer_adoption`, `release`, `copy` and `adopt` (`zen/kernel/kernel.hpp`);
`WeaveTransfer` (`zen/switchboard/transfer.hpp`); suite `adoption`: a release adopted only by the
Kernel whose offer it names, a release refused once its weave is reloaded or unloaded, an offer holding one release and spent by one adoption, a guessed
number and a withdrawn and a destroyed Kernel's offer refused, a moved-from release adopting
nothing, a speech the giver allowed refused on the adopter, a weave whose role is held on the
adopter refused whole with its queue kept, `loom.kernel.Adopted` refused from a weave and
published once by the host, the waiting envelopes delivered once in order and logged as moved, a
copy given each of them, an ask waiting for a moved weave ended once, a moved weave's kept answer
unspendable and a copy's, a moved weave told its kept ask ended with the late answer logged as
moved, and no release or adoption from inside the weave's own handler or while a bus dispatches
(a use after free under the sanitizer before that guard); `Released::between_looms` and
`Kernel::adopt(const ZenHandOver*)` (`zen/kernel/hand_over.h`); suite `between_looms`: the same
between a program and a library that each hold a Loom, the weave serving on once its giver's library
is closed, a stranger in either copy told nothing, a giver that keeps the weave after all, and doors
of another version, without slots, or saying what no Loom says, each refused with nothing changed;
and in suite `box` (`tests/test_box_moves.cpp`) the same for a boxed weave: what it holds beside its
state is there, and a box's memory or what is said beside it that no box holds is refused.
