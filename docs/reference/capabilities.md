# Capabilities — reference

Authority: who may say what, to whom — and what the OS is asked to contain.
Laws: [GATE-03](../laws/admission-laws.md),
[GATE-05](../laws/admission-laws.md#gate-05--baseline-authority-is-admission-time-delegated-authority-is-live-effective-authority-decides),
[MSG-02](../laws/messaging-laws.md).

## The grant (in-process)

Every weave carries a `Grant`, default **empty** (minimal authority). Send
rules select shape→target (`allow_to_any`, `allow_any_to`, `allow_to_role`,
`allow_any`); the bus authorizes each weave-originated delivery against its
sender's **effective** authority **at delivery**, before role resolution and
before the gate (`CapabilityDenied`). The host is the only origin of authority,
and a weave still cannot widen itself — but a host may appoint an
administrator, so the sentence has three parts rather than one:

```text
BASELINE   attached by the host at admission (register_weave / Kernel::load /
           IsolationHost::mount) and never changed thereafter
DELEGATED  replaceable at any time by a holder of a host-minted GrantAuthority,
           on the ONE subject that capability names, within its ceiling
EFFECTIVE  baseline union delegated — what the bus checks, at delivery
```

`Grant` therefore has two halves, and the type says which is which: a
`LiveAuthority` (send rules, observe rules and call rules), plus containment
policy. Only the first is delegable, because only it is read at the moment of use.

### A call rule

`Grant::allow_call(role, shape, version)` lets a weave call the function the
holder of `role` provides for the input shape (`shape`, `version`)
([calls](messaging.md#calls-a-function-of-its-argument-alone)). Absent by default,
as an observe rule is, and exact on both axes: one role, one input shape, no
wildcard. A send rule and an observe rule are never read for a call, and a call
rule is read for nothing else: it is narrower than observing, since a caller
learns one answer and never sees what the function's provider holds. It is read
at each call, from the caller's effective authority, before the role is resolved;
it is delegable as the other live rules are, and contained only by the same rule.

## Live delegation

`host_grant_authority(bus, subject, ceiling)` — the one expression that mints
one, in [`zen/host/grant_wiring.hpp`](../../include/zen/host/grant_wiring.hpp),
needing a `Switchboard&` exactly as lifecycle minting does. The capability
carries **which board** issued it (weakly — it expires with that Loom), **which
subject** it governs, and the **ceiling** it may never exceed. The holder is an
ordinary weave: from inside an ordinary handler it calls
`mail.delegate_authority(cap, requested)` and `mail.describe_authority(cap)`.

| | |
|---|---|
| what it can change | the subject's delegated send rules and observe rules — atomically, as one replacement (grant, revoke, widen, narrow are all this) |
| what it can never change | the baseline (a union cannot subtract), any other subject (the subject is *in* the capability, so there is no argument to point elsewhere), and OS/filesystem/resource reach (`LiveAuthority` has no words for them) |
| what it can read | that one subject's baseline, delegated and effective authority — through the same predicates the bus applies, so an administrator needs no second map that merely believes what the Kernel enforces |
| how it fails | `NoAuthority` (inert), `ForeignBoard` (another Loom's, or a dead one), `DescribeOnly` (a capability that [only reads](#doors)), `NoSuchSubject`, `ExceedsCeiling` — and on every one of them, nothing changed |

**The ceiling is not the holder's own grant.** "What a Weaver may say" and "what
a Weaver may hand out" are different questions, and only the host answers the
second. Containment is semantic: `any` contains each exact selector; a rule
naming an **role** and a rule naming a **WeaveId** contain one another in
neither direction, whoever holds that role right now — otherwise today's
routing would become permanent authority.

**Revocation is effective at delivery**, including for a message queued while
the authority was still held: nothing on an envelope remembers what was true
when it was authored. And the administrator never becomes the sender — no
message is queued at all, so the governed subject retries its own action and
the target sees the subject.

### Doors

A send rule to a role may name a **door**: a name finer than the role,
which the role itself judges when an act reaches it. `allow_to_role(shape,
version, role, door)` on a `LiveAuthority` or a `Grant` makes one; the door is a
[`loom::Door`](../../include/zen/switchboard/door.hpp), made only by
`Door::parse`, which refuses a malformed spelling in words.

```text
<role>/*              every door beneath the role
<role>/<pane>         the pane's own door
<role>/<pane>:<id>    a control of the pane; <id> may be *, or end in .*
<root>:<id>             a root the role declares, such as arrange:<id>
```

A name is segments of letters, digits, `-` and `_` joined by single dots, and
`*` stands only as a whole last segment or as an id's tail after a dot:
`zengine.files*`, `builder.build*` and a bare `*` are malformed.

**Containment compares whole segments.** `<role>/*` contains every pane door
beneath the role; `<role>/<pane>:*` contains the pane's controls and not the
pane's own door; an id ending in `.*` contains the ids beneath it. So
`zengine.files/*` never contains `zengine.files-evil/x`, and `builder.build`
never contains `builder.build-realize`. A ceiling judges a door rule by this: a
ceiling of `ControlRequested v1 -> role zengine.workshop door zengine.files/*`
lets its holder install a Files door and refuses a Builder one.

**The door axis is disjoint both ways.** `permits_role(shape, version, role,
door)` is answered by door rules alone: a door-less rule, an `any` rule
included, answers no door question, and a door rule answers no door-less one.
Containment follows the predicate, so a door-less ceiling holds no door rule and
a door ceiling no door-less one. Every question delivery asks is door-less, so
**a door rule authorizes no delivery**: no act carries a door, and the bus, the
bridge and the dynamic ABI carry none. A door rule is read by the role it
names, through `describe_authority`, at the act it governs. Loom holds the
grammar; the role answers what a door names.

A door is rendered with its rule, as `ControlRequested v1 -> role
zengine.workshop door zengine.files/*`, wherever a rule is said: in an
`AuthorityView`'s rules and in a Weaver's prompt and description. A host's
[authority file](../guides/running-loom.md) holds no doors: a door rule is
installed live, within a ceiling, and a door written in the file is refused in
words.

**An owner that only reads** holds
`host_describe_only_authority(bus, subject)`
([`zen/host/grant_wiring.hpp`](../../include/zen/host/grant_wiring.hpp)): a
`GrantAuthority` that answers `describe_authority` and refuses every install
through it `DescribeOnly`, the empty authority that revokes included. A role
judging a subject's doors must read them and must not be able to take them
away.

### Reading an actor's authority

A weave that judges an act at its own door by the actor's authority need not
hold anything over that actor. The authority reader,
[`loom::host::AuthorityReader`](../../include/zen/host/authority_reader.hpp),
answers `zen.AuthorityAsked{subject, shape, version, role, door}` with
`zen.AuthorityAnswered{subject, present, permits}`: whether the subject is a
live participant now, and whether its effective live authority, its baseline
and what was delegated to it since, lets it send that shape to that role, at
that door when one is named. An empty `shape` asks presence alone.

The answer is two facts at the moment of the ask and hands its asker nothing:
no capability, nothing to spend, install or keep to read again. The next act is
judged again by whoever it reaches. Who may ask is the asker's grant to send
`zen.AuthorityAsked` to the reader; a weave not granted it is
`CapabilityDenied` at its send. The reader is host wiring, made with the
`Switchboard` it reads, and mints for each ask a describe-only authority that it
drops before it answers; it keeps counters and nothing it read. A host mounts it
with `authority_reader_grant()`.

### Reading who is on the bus

A weave that needs the bus's facts about its participants -- who holds a role,
at which incarnation, what that holder accepts and declares it emits, and every
participant a line can be addressed to -- reads them as a Sense, inside its
handler, with nothing asked and nothing waiting: Loom's participants claim,
[`loom::host::Participants`](../../include/zen/host/participants.hpp), made as
the role `loom.participants` (`kParticipantsRole`). Each row is one participant
as the bus holds it: its id, its roles in binding order, whether it is alive,
its life and incarnation, whether it accepts any registered shape, and the
shapes it accepts and declares it emits, by name and version. A weave built by
hand on `loom::Weave`, one mounted natively and one loaded are read alike,
since the row is the bus's record and no weave's own answer; a sealed candidate
has none. The claim is derived
([SENSE-08](../laws/sense-laws.md#sense-08--a-derived-claim-is-made-at-each-read-and-is-never-behind-what-it-is-made-of)):
Loom makes its value at each read from the tables routing resolves against, so
it is never behind them ([role truth](kernel.md#role-truth)).

Reading it takes an observe rule for `zen.Participants` v1,
`allow_observe_participants(grant)`, absent by default; a reader not granted it
is refused `NotAuthorized` before the lookup and learns nothing, and no reader
needs `allow_observe_any` for it. It hands its reader nothing to spend: a row
names what a participant declared, never what it may send, which stays its
grant's and is asked of the authority reader at each act, and it carries no
handle, grant or capability. Its claimant is host wiring: `mount_participants`
mounts it in its role and makes the claim through the bus's derived-claim door
(`DerivedClaims`), which takes the `Switchboard` no message can hand a weave.
The role is Loom's own, on every bus, whether or not a claimant is mounted: a
registration or a load naming it is refused, and no commit, admission or
prepared replacement moves it off the claimant; `DerivedClaims::mount_claimant`,
the door `mount_participants` goes through, alone binds it
([MSG-13](../laws/messaging-laws.md#msg-13--a-weave-answers-to-the-set-of-roles-it-was-bound-to)).
So a host that mounts no claimant has no Loom's claim for a reader to trust,
rather than another weave's under its name. Another weave's claim of a shape
named `zen.Participants`, personal or as a role of its own, is under another key
and is never read as Loom's. It reaches no
farther than its bus: the observation relay carries messages and the bridge
offers no read of a claim. Whether a Kernel loaded a participant is the Kernel's
book, answered by `QueryParticipant`.

### When delegated authority can first be installed

A capability names a subject, and a subject does not exist until the Kernel has
registered the weave. So the earliest moment a host can install what a person
already approved is **after registration**, and the latest moment that is still
useful is **before the new incarnation is told it is live** — because a weave
that begins working on `zen.Activated` uses its authority in that very handler.

Those two moments have exactly one window between them, and it is inside
`ControlWeave`'s own delivery (`kernel/control.hpp`): everything the door queues
afterwards is FIFO, and the asker always hears last. A host that installs
authority when the *load operation answers* is therefore necessarily one turn
late — its subject's first breath is refused `CapabilityDenied` under a
permission the person had already granted, and the tap shows the activation, the
refusal, and the installation, in that order.

`loom::LifecycleAdoption` is that window offered to the host, as host-supplied
wiring handed to `mount_control` beside the `LifecycleAuthority`:

| | |
|---|---|
| `admitted(mail, name, id)` | a committed incarnation, before `zen.Activated` is queued for it. `id` is the **Kernel's** fact about what it registered, never a payload |
| `retired(mail, name)` | after an unload, by name, for `UnloadLibrary` and `UnloadRole` alike |

It decides nothing: the operation has already committed when it is called, and
the callback's outcome cannot refuse it. Admission — *may this code run, and what
is its baseline* — is a different question, two stages earlier, and stays with
[`AdmissionPolicy`](#admitting-a-loaded-artifact). What this adds is only that a
host with standing decisions can make them effective in time.

Because the window belongs to the **door**, every route that can load anything
passes through it: a host's own boot walk, a weaver command, and an ordinary
`zen.LoadWeave` a weave sends to the Manager of its own accord. A host that
adopted at one of its own call sites would govern only the artifacts that
arrived that way. The supplied host adopts here
([running Loom](../guides/running-loom.md)).

This is **message authority only**. It does not make grants mutable: an
isolated child's namespace, mount view and cgroup leaf were built before it
ran, and no write in this process moves them.

**The supplied holder of one is the [Weaver](weaver.md)** — an ordinary
weave that puts an authority request in front of a human being and installs the
answer. Keep the four apart: the **Kernel** enforces, a **`GrantAuthority`** is
the administration mechanism, the **Weaver** is one policy delegate, and the
**weaver seat** is a WeaveId a host chose to treat as the user. None of them
implies the next, and the current console is a *bootstrap* weaver rather than
a permanent user identity.

**The trust boundary is which bus you hold.** A weave holds only a `WeaveBus`
(`Mail`): it stamps the weave's own identity on everything and routes through
the gated path. The concrete `Switchboard` — `send`/`publish` ungated, grants
assigned, lifecycle authority mintable — is host root authority. Holding a
`Switchboard&` *is* being a host for that Loom, and only that Loom
([LIFE-04](../laws/lifecycle-laws.md)).

Three tiers that never imply each other: public **shape** (anyone may
represent it) · exact **grant** (permitted to emit it) · **authority**
(lifecycle/answer standing, never grantable through the message system).

**The grant bounds speech, not memory.** Everything above is *bus* authority,
and in-process it is the only authority Zen mediates. A native weave —
compiled in, or `dlopen`ed by [the kernel](kernel.md) — executes in the host
process's own address space and can read and write host memory directly,
without sending anything. Admission, grants and role routing do not create
memory isolation and cannot: **an in-process weave is trusted at the
process-memory level**, which `Kernel::containment_note()` states in one line
(*"in-process; trusted; no OS sandbox"*). Projecting a capability onto a
boundary the OS enforces is what the next sections are for, and that is a
different mechanism with a different threat model — see
[guides/dynamic-weaves](../guides/dynamic-weaves.md#what-loading-it-in-process-means).
A weave built as a WebAssembly module is not native code, and runs in
[a box](#the-box-a-weave-built-as-a-webassembly-module) with a threat model of
its own.

## Hosting and enforcement tiers

Source comments in [`grant.hpp`](../../include/zen/switchboard/grant.hpp),
`include/zen/isolation/**`, `src/isolation/**` and the isolation suites use
`B1` to `B5` as shorthand for **which boundary one `Grant` is being projected
onto**. The grant is the single source of truth; a tier names the mechanism
that enforces part of it, and the reach that mechanism has.

| Tier | Boundary | Mechanism | What it projects |
|---|---|---|---|
| **B1** | message | the Switchboard, in-process | send rules and observe rules, read at every delivery and every observation |
| **B2** | process | a child `zen-weave-host`, bridged by a proxy weave | crash containment and host-memory separation — and nothing else |
| **B3** | OS capability | user + network namespace | `os_cap` — `Network` today |
| **B4** | filesystem view | private mount namespace, `pivot_root` | `FsAccess`, all five graduated levels |
| **B5** | quantitative resource | a per-weave cgroup-v2 leaf | `ResourceLimits` — memory, pids, cpu weight |
| **the box** | the module's own memory | Wasmtime, in the host's process (`LOOM_ENABLE_WASM`) | crash containment and host-memory separation without a process; memory from `ResourceLimits`; steps, time at its imports and the bytes it hands the host, each bounded per entry; no OS capability, no filesystem — [below](#the-box-a-weave-built-as-a-webassembly-module) |

**They are not a ladder.** A higher number does not contain a lower one, and
nothing here is monotone:

- **B1 is always on.** A child's output is re-admitted through the same gate and
  authorized against the same grant, so out-of-process hosting *adds to* B1
  rather than replacing it;
- **B2 is the prerequisite for B3–B5** — each of them needs a child process —
  but B3, B4 and B5 are independent of one another. `unshare_isolation(network,
  filesystem)` takes two separate booleans, and each capability is resolved on
  its own: a child may have an enforced network namespace and no private mount
  namespace, or the reverse;
- **each capability records its own outcome** — `Enforced`, `Granted`
  (deliberately given, so real power rather than containment) or `Uncontained`
  (requested, unenforceable on this host, dev-mode let it run visibly).
  `containment()` iterates them and reports only what was imposed *and*
  positively re-confirmed.

**Authority and containment stay separate.** B1 is Loom authority — what a weave
may *say*. B2–B5 are OS mechanisms — what a process may *do*. They meet only in
that one `Grant` carries both halves, and even there the halves answer at
different moments
([GATE-05](../laws/admission-laws.md#gate-05--baseline-authority-is-admission-time-delegated-authority-is-live-effective-authority-decides)):
send and observe rules are read live off the stored value, while `os_cap`,
`FsAccess` and `ResourceLimits` are consumed **once**, before the child runs,
into namespace/mount/cgroup state this process cannot revisit. Widening a
weave's message authority therefore weakens no OS boundary, and an OS sandbox
authorizes no message.

**What is enforced.** `Network`, the five `FsAccess` levels
([the view is enumerated below](#the-filesystem-view-what-is-in-it)) and the
three resource dimensions ([subject to
delegation](#delegation-is-what-makes-a-resource-cap-real)) are imposed and
re-confirmed; `os_cap::SpawnProcess` is declared vocabulary with no enforcement
behind it. **B2–B5 are Linux/WSL only** — the sandbox is native and
platform-specific. A Windows build carries the portable subset, where a library
is in-process and B1 is the only tier that applies to it; the box runs wherever
the kernel does, Windows included.

**Scope, stated narrowly.** "B3, the syscall boundary" means a withheld
capability makes the syscall itself fail — a fresh `connect()` returns
`ENETUNREACH` — **not** that syscalls are filtered. Seccomp is not implemented,
and `containment()` says so in as many words (*"syscalls: not enforced (seccomp
is a separate, later decision)"*). No tier here is a claim of kernel-escape
resistance, or of safety against arbitrary hostile native code; what each one
covers and does not is [three separate
facts](#the-exec-boundary-three-independent-facts).

### The box: a weave built as a WebAssembly module

A kernel built with `LOOM_ENABLE_WASM` runs a weave compiled as a wasm32 module
in a box: Wasmtime, inside the host's process
([kernel](kernel.md#a-weave-built-as-a-webassembly-module)). It is a mechanism of
its own, not B2 plus something: it needs no child process. Against the tiers:

- **B1, the same.** Every door the module calls is the host's own table for the
  delivery in progress, so what it says is stamped, gated and authorized exactly
  as a library's speech.
- **What B2 gives, without a process.** A trap ends the instance and not the
  host; the module addresses only its own linear memory, which the runtime checks
  on every access and the box checks on every span and name a door is handed.
  Since it runs inside the host's own delivery it keeps every door a B2 child
  nulls: answers, deferred answers, role speech, claims and observations, joint
  offers, calls, and the provenance a delivery carries.
- **B3 and B4: nothing to project.** The module can import no socket, no
  descriptor and no clock, and every import outside the host's doors is refused
  when the module is opened. A grant giving an OS capability or a filesystem
  level other than `None` is **refused at the mount, in words, and never
  narrowed**; a boxed weave that needs the network or storage asks a broker by
  role, as a contained one does.
- **B5, in part.** Memory comes from `ResourceLimits`. Steps, which B5 has no word for, are bounded
  per entry from the host, and so are an entry's time, read at each import the module calls, and
  the bytes the host holds of what an entry writes
  ([bounds](bounds.md#a-boxed-weave-loom_enable_wasm)). A `pids` ceiling holds, since a box starts
  no process; a cpu weight is refused, since the box runs on the host's own thread.

The box is judged once and reported per instance. Its file's size and its import set are judged
when the module is opened, from the file's own bytes before anything is compiled, and cannot
change after; its memory is fixed at the mount, and its steps, its time and what the host holds
of it at every entry. **`Kernel::containment(name)` says what one boxed instance is held to**,
from the box's own state and never from the grant's ask: the runtime, crash containment or its
quarantine, its memory and whose bound it is, its steps and its time, the reach it is refused,
the reloads its traps have spent of those a box gives, and the tier's scope below. After a reload
it describes the image then running, so a weave reloaded from its library into its module says
the box's line, and back in its library the note.

**The box's honest threat tier: escape-tier for memory and reach, bounded by the
runtime's correctness; abuse-tier for time; nothing for side channels.** The
sandbox below stops buggy or greedy code; the box claims more, and exactly as far
as its runtime:

- **Escape, in scope.** The module's code is not native code. The runtime compiles
  it from a format whose memory accesses are checked and whose control flow cannot
  leave its own functions, so reaching host memory or a syscall is an escape from
  the runtime, not an ordinary act.
- **Bounded by the runtime's correctness.** Wasmtime is native code the host
  trusts at the process-memory level, like any in-process code: a bug in its
  compiler or runtime is an escape. The claim is "contained unless Wasmtime is
  wrong". A box inside a process boundary too, and seccomp, are named and unbuilt.
- **Abuse-tier for time.** Its steps end every entry, and the host's clock ends one at the next
  import it calls once `kBoxEntryMilliseconds` have passed; between entries the module does not
  run at all. Within both it may spend them on every delivery it is given. Steps count
  instructions and not time, and the clock is read only at an import, so a module that calls none
  holds the host's thread until its steps end, which measured seconds
  ([what a box does not bound](bounds.md#a-boxed-weave-loom_enable_wasm)): a boxed weave can slow
  its host, and cannot hold it.
- **Nothing for side channels.** The box withholds the clock, the turn's time and
  date a delivery carries included, unless its grant gives it time
  (`Grant::with_time`); but the host's own delivery rhythm is a clock, and timing and
  speculative-execution channels are not addressed. A contained child is handed the
  turn's time across the pipe on the same grant
  ([the turn's time](dynamic-abi.md#the-turns-time)).
- **A provider's function, imposed pure.** A boxed weave's provided function runs in a store of
  its own, made for the call and dropped after it: no weave is made in it, it is held to the
  box's default memory, and every door refuses there. It can reach no weave, its own included,
  and nothing it writes outlives the call. Its whole run is one entry; called from a boxed
  weave's entry it has no entry of its own and runs on the steps and the time that entry has
  left, so a module buys neither by calling
  ([calls](messaging.md#calls-a-function-of-its-argument-alone)).
- **What a module hands its host, bounded.** The host holds of one entry's writes to its sinks
  no more than the box's own memory bound, and a write past it traps the instance before a byte
  is copied. What a module writes to its standard output, the names it gives its imports and the
  words the runtime says of its traps reach the host as one bounded line each, every byte
  outside printable ASCII spelled out, so a module forges no line of the host's and steers no
  terminal. A box gives an instance at most `kBoxMaxReloads` reloads, whatever its weave's own
  policy names.
- **Not denial of service through the host.** Host-side decode of the module's
  bytes spends the decode bound, and what its waiting messages hold is bounded as
  a whole, counted before they are decoded
  ([below](#work-the-host-does-on-behalf-of-a-contained-participant)); retained
  answers and service state keep their own bounds, as for any participant.

## Where a grant comes from (the powerbox)

The floor: unknown mods mount with the default grant plus a send-rule to the
storage **role**. Anything above the floor is a persisted, content-hash-keyed
grant record only the host writes. Brokers prove the pattern: an
out-of-process **StorageBroker** (role `"storage"`) scopes each mod's keyspace
by the stamped sender, a number each run of the host hands out anew, and so
keeps it for that run alone: a broker newly made empties its root before it
serves anyone; a **NetworkBroker** (role `"net"`) does allow-listed
TCP for weaves that themselves hold no OS network capability. The ask
(`zen.CapabilityAsk`, `ZEN_ASK`) is advice, never authority.

## Admitting a loaded artifact

The same rule, one layer up, for the **in-process** kernel: a `dlopen`ed weave's
baseline comes from the host's **admission policy**
([`zen/kernel/admission.hpp`](../../include/zen/kernel/admission.hpp)), and a
`Kernel` on which no host has called `admit_with(...)` admits nothing at all. There
is no default grant: the three-argument `Kernel::load`, the control door and
`load_candidate` all reach an artifact through one door, and the policy is asked
there, so no route can hand out authority the policy did not.

A policy is asked **twice**, and the two questions are different:

| stage | when | what a refusal means | the verdict's grant |
|---|---|---|---|
| `Open` | before the library is opened | no code from that file ran in this process | ignored |
| `Speak` | after the manifest crossed the gate, before registration | it ran, and may say nothing | becomes the **baseline** |

`AdmissionKind` says which door is asking — `Load`, `Candidate` (a prepared
replacement's successor, PR-01) or `Reload`. A **reload asks about the new bytes**
and cannot re-grant: it keeps the incumbent's `WeaveId` and therefore its baseline,
which [GATE-05](../laws/admission-laws.md) freezes, so only its yes-or-no is
consulted. A host that wants reloaded code to hold different authority refuses the
reload and replaces the artifact instead.

**Which build it is — known only if the policy asks.** `AdmissionRequest::build` names the
artifact by its bytes: `build.content_id()` is the same truncated SHA-256 the isolation
ledger keys by. It is worked out the first time a policy asks, by reading and hashing the
whole file — for a multi-megabyte Debug image, a large fraction of a second — and never
otherwise, so a policy that decides without the bytes (`trust_every_artifact`,
`admit_nothing`, a decision by name) makes the Kernel read nothing. The Kernel makes **one**
identity per operation — a load, a candidate, a reload — and both stages share it: a policy
that asks twice, at both stages or through a copy of the request it kept, gets one reading,
and every answer describes it. The next operation reads again; an earlier attempt's answer
is never taken as proof of the current bytes, and neither is a path, a size or a
modification time. A pin belongs at `Open`, where the identity describes the file before its
code has run; first asked at `Speak`, it describes the file after. A file that cannot be read
answers `identified() == false`, with `failure()` saying why — there is no way to see an
identity nobody asked for, so none can pass for a build or for a failure.
`loom::file_content_id_scans()` counts every reading, which is how the `admission` suite
tells whether an operation did identity work at all, rather than timing it.

Two things this is **not**:

- **Not containment.** Refusing at `Open` is a decision about a *file*; it is the
  only containment an in-process kernel has, and it is not a sandbox. What a policy
  grants at `Speak` bounds **speech** and nothing else — the loaded image still
  shares this address space ([what loading it in-process
  means](../guides/dynamic-weaves.md#what-loading-it-in-process-means)).
- **Not derived from the artifact.** `AdmissionRequest::declared` carries the
  manifest's `zen.CapabilityAsk` so a host can *show* a person what was asked for.
  Nothing consults it to produce a grant. (The manifest's `emits` section —
  since ABI v9 — says which shapes the artifact declares it may send, by definition:
  vocabulary the host claims into its agreement wall and may show a person beside
  the ask. It names no destination and produces no grant either; send authority
  still comes from the host's own knowledge — see [known
  seams](known-seams.md#a-manifest-says-what-a-weave-accepts-and-since-abi-v9-what-it-declares-it-says--never-what-it-asks-leave-to-send-where).)

A host that wants every artifact trusted asks for it by name —
`trust_every_artifact("why")` — and the `why` comes back in every verdict, so a
reader can grep for who decided to trust everything and find their reason beside it.
The supplied host (`loom-host`) instead reads a per-install file of the person's
standing decisions; see [from nothing to a running
weave](../guides/running-loom.md).

## OS containment (out-of-process, Linux/WSL)

A weave may instead run in a child process (`zen-weave-host`),
indistinguishable on the bus, its output re-admitted through the one gate with
the sender stamped from the connection. The sandbox imposes, per grant flag,
and **positively re-confirms** from the kernel's own view:

- **Network** — user+net namespace; a real *fresh* `connect()` gets
  `ENETUNREACH`. What that does and does not cover is
  [three separate facts](#the-exec-boundary-three-independent-facts);
- **Filesystem** — `FsAccess` graduated levels (None → ReadOnly → WriteScoped
  → WriteNoExec → WriteAnywhere) via a private mount-namespace allow-list
  view. The view is built by *addition*, so what it contains is enumerable —
  [the inventory is below](#the-filesystem-view-what-is-in-it), and it is
  written out rather than summarised because a slogan cannot be checked;
- **Resources** — per-weave cgroup-v2 leaf; conservative computed defaults.
  `with_unlimited_memory()` removes the memory cap **alone** — no grant
  removes `pids.max`, so **no grant can license a fork bomb** (structural).
  The fork-bomb stop is `pids.max`, which the host can only impose **where
  the pids controller is actually delegated to it**; where it is not, the
  attestation says `FORK-BOMB STOP NOT ENFORCEABLE` rather than claim a cap
  nothing wrote ([below](#delegation-is-what-makes-a-resource-cap-real)).

`containment()` reports only what was actually imposed *and confirmed*, and
the runtime **fails safe** when it cannot confirm (dev-mode converts a
known-gap refusal into a visibly-uncontained warning — never a false claim).

### The filesystem view: what is in it

`build_view_plan` (`src/isolation/host.cpp`) constructs the child's whole
world by **addition**: a fresh `tmpfs` root, a fixed set of read-only binds, an
optional writable submount, then `pivot_root` into it and detach the old root.
Nothing carries over implicitly, so the view is exactly this list — which is
why it is a list rather than a sentence about secrets.

**Present at every level, including `FsAccess::None`:**

| In the view | How | Why it is there |
|---|---|---|
| `/usr`, `/lib`, `/lib64`, `/bin`, `/etc` | recursive bind, **read-only** (each only if it exists on the host as a directory) | the dynamic loader's closure — `zen-weave-host` and the weave `.so` cannot start without it |
| the directory holding `zen-weave-host` | recursive bind, read-only | so `execve(exe)` resolves *inside* the view |
| the directory holding the weave's `.so` | recursive bind, read-only (skipped when it is the exe dir, or under it) | so `dlopen` resolves inside the view |
| `/` itself | the `tmpfs` root, remounted **read-only** after its mountpoints exist | otherwise the read-only/noexec intent would leak through a writable root |

**Added by level:**

| Level | Extra | Writable? |
|---|---|---|
| `None` | — | nothing is writable |
| `ReadOnly` + a granted path | that host tree, recursive bind | no |
| `WriteScoped` + a granted path (only the StorageBroker's grant carries one; a mod is `None` and never gets a path) | that host directory bound at `/scratch` | **yes**, and **persistent** (real host storage) |
| `WriteScoped` with no path | a fresh `tmpfs` at `/scratch` | yes, ephemeral |
| `WriteNoExec` | a fresh `tmpfs` at `/scratch`, `MS_NOEXEC` | yes, ephemeral, no native `execve` from it |
| `WriteAnywhere` | **no view is built at all** — this level resolves to *granted*, not *contained*: the unrestricted host filesystem, by the grant | yes, everywhere |

**What `FsAccess::None` removes.** Everything not in the first table — the
host's home directories, `/root`, `/var`, `/tmp`, `/opt`, `/srv`, `/mnt`,
`/media`, `/sys`, and any host path outside a bound tree — and there is no
writable location anywhere in the view. Two removals worth naming because
software assumes them:

- **`/proc` is deliberately not mounted.** PIDs are not namespaced, so a
  `/proc` in this view would be the *host's* process table. Its absence
  removes a whole class of reach — and is also why the exec-boundary sweep
  below cannot use `/proc/self/fd`;
- **`/dev` is not mounted either** — no `/dev/null`, no `/dev/urandom`, no
  `/dev/tty`. A weave must not assume a device node exists. This is a
  *filesystem* absence and nothing more: `getrandom(2)` is a syscall and is
  unaffected, since no seccomp filter is applied (see the threat tier below).

The old root is unmounted (`MNT_DETACH`) rather than merely left
unreferenced, so it cannot be walked back into.

**What `FsAccess::None` does *not* remove**, stated exactly because this is
the half a summary loses:

- **`/etc` is present and readable at every level.** Whatever the host keeps
  there is in the view — `passwd`, `group`, `hostname`, `resolv.conf`, the CA
  bundle, and any application configuration or credential a deployment has put
  under `/etc`. Nothing filters it; the whole tree is bound;
- `/usr`, `/lib`, `/lib64`, `/bin` likewise — the full system software set,
  read-only, including whatever a deployment installed there;
- **the deployment directory.** The exe dir and the `.so` dir are bound whole,
  so a weave can read its *siblings*: other weave artifacts, and any data file
  a host placed beside them.

So the honest sentence is: **the view contains the system software set, the
system configuration tree, and the deployment directory — read-only — and
nothing else unless a grant added it.** A secret is absent here only if it is
not in `/etc` and not beside the artifact. That is a real and useful boundary;
it is not "secrets are absent" as an unconditional claim.

Writable submounts are noexec **only** at `WriteNoExec`, and even there the
block is native `execve` — not code an interpreter already inside the view
chooses to run.

### Delegation is what makes a resource cap real

Every cgroup dimension is written **only where its controller is delegated to
this host**, and each is reported per dimension:

| Dimension | Where delegated | Where not delegated |
|---|---|---|
| memory | `memory<=NMiB` — or `memory unlimited-by-grant` where `with_unlimited_memory()` opted out, which is a grant fact and not a delegation one | `memory UNCAPPED (no memory controller delegated — not enforceable on this host)` |
| pids (the fork-bomb stop) | `pids<=N`, and the honest scope reads *"pids.max bounds a fork-bomb (no grant licenses one) where the pids controller is delegated"* | the **headline** reads `resources: memory contained but FORK-BOMB STOP NOT ENFORCEABLE (no pids controller delegated — pids.max unset)`, and the scope clause says a fork bomb is bounded only by the host-wide pid limit, not per-weave |

The headline carries it rather than a footnote: an absent fork-bomb stop is at
least as load-bearing as a not-contained network cap, so it is surfaced as
prominently. The confirmation clause is qualified the same way — where pids is
not delegated there is no `pids.max` to read back, and the string says that
instead of implying a readback that never happened.

**So the guarantee is conditional, and the condition is nameable.** Where the
pids controller is delegated and imposed, a fork bomb is bounded by `pids.max`
even under `with_unlimited_memory()`, and no grant lifts it. Where it is not,
the runtime does not claim it: `resource_note` / `resource_attestation` are
pure functions with unit tests for **every** delegation posture, so each
posture's exact wording is pinned rather than assumed. The lattice is the
same everywhere — *detect · impose · positively reconfirm · report only what
was imposed* — and a host that cannot enforce at all refuses the mount rather
than downgrading it (dev-mode converts that refusal into a visible
uncontained warning, never a false claim).

### The exec boundary: three independent facts

Do not read any one of these as the others. A
**capability namespace** decides what a *fresh* attempt can reach — and nothing
else. It says nothing about a descriptor that was **already open** and crossed
`execve`, nor about what the child was **told**. Each has its own boundary:

| fact | what decides it |
|---|---|
| namespace / resource containment | the netns, mountns and cgroup leaf, positively re-confirmed |
| **descriptor** inheritance | the exec-boundary sweep — an explicit allow-list |
| **environment** inheritance | the authored child environment — explicit entries only |

**Descriptor hygiene.** Every spawn of `zen-weave-host` goes through one
fork/`execve` path, and immediately before `execve` the child closes **every
descriptor except an explicit allow-list**. The embedding host's own
descriptors — which Loom never created and cannot annotate — do not cross.

The intentional set is exactly:

```text
0, 1, 2    stdin/stdout/stderr — DELIBERATELY KEPT.
           An intentional ambient capability, not an oversight: the child
           shares the host's console, which is what carries its crash and
           sanitizer output. It is the one ambient reach that survives.
3          the weave-host protocol transport (the socketpair end).
```

Mechanism: `close_range(2)` where the kernel has it (called by syscall number,
so no glibc floor moves), otherwise enumeration to the `RLIMIT_NOFILE` **hard**
limit. `/proc/self/fd` is deliberately unused — the restricted view does not
mount `/proc`. If **neither** can be applied the spawn **refuses**; a child
that kept the host's descriptors is never allowed to run under a containment
claim. Loom's own sockets additionally set `FD_CLOEXEC` at creation, which is
defence in depth and explicitly *not* the boundary.

**The environment is authored, not inherited.** Handing `execve` the host's
`environ` would give a weave at `FsAccess::None` with no network the host's
`HOME` and `PATH`, the addresses of the session bus, the compositor and the
audio server, whatever tokens the embedding process holds — and any `LD_*`,
which the loader acts on *before* any Zen code in the child runs. None of that
is a capability Zen grants; it would cross only because the host possessed it.

The child's environment is built entry by entry, and the authored set is:

```text
<empty>
```

That is a measurement, not a preference. On the reference toolchain (Linux and
GCC), in Debug, Release and the sanitizer build, `zen-weave-host` reaches `main()`, completes loader startup,
`dlopen`s a real weave, checks the ABI and constructs the instance under
`env -i`; the binary carries no `RPATH`/`RUNPATH`, and every library it needs
(including `libasan`/`libubsan` in the sanitizer lane) resolves from the system
paths the view already binds. Sanitizer behaviour is compiled in
(`-fsanitize=… -fno-sanitize-recover=all`); this tree reads no `*SAN_OPTIONS`
anywhere, so none is forwarded and none is needed.

Default deny is **structural**: the builder starts empty and the only way in is
an explicit entry, so a variable a future host introduces is absent without
anyone maintaining a list. There is no blacklist — a blacklist of
secret-looking names leaves every unlisted variable's authority intact. If the
authored environment cannot be constructed the spawn **refuses**; it never
falls back to `environ`, and there is no option that disables this.

Two consequences worth stating plainly: a host-set `LD_PRELOAD` (or any `LD_*`)
does **not** reach the sandbox, and a host-set `ASAN_OPTIONS` does not
configure the child's sanitizer runtime.

What this does **not** say: the control fd is a real channel to the host, by
design — *contained* means no external reachability, not no IPC.

**The honest threat tier: abuse, not escape.** The sandbox stops buggy or
greedy code. seccomp is the named, unbuilt escalation to escape-tier. Any
prose implying "hostile-proof" is wrong; say abuse-tier. The box's tier is its
own, escape for memory and reach and abuse for time
([above](#the-box-a-weave-built-as-a-webassembly-module)).

### Work the host does *on behalf of* a contained participant

A cgroup bounds the child's own process. It does not bound work the child asks
the **host** to do, and the host does real work for it: an isolated child
declares its schemas in its manifest, the host registers them, and the host then
parses and admits that child's emissions in the host process, before any grant
is consulted. Anything unbounded on that path is a resource cap the sandbox
exists to impose and does not.

One such path is closed and pinned: **an isolated participant cannot command
unbounded host-side decode materialization through a compact serialized value.**
Every decode of untrusted bytes spends one shared, host-owned allowance of
`kMaxDecodedCells`, spent before the structure exists
([bounds](bounds.md#the-decode-materialization-bound)) — the same central
decoder every seam funnels through (child emissions, manifests, snapshots,
Bridge frames, dynamic-library bytes, persistence loads).

And the second half of that path, because one value's bound is not a bound on
many: **what one sender's waiting messages hold is bounded as a whole**, so a
contained sender cannot command the host's memory, or the work it owes that
sender, by sending many values instead of one. A message waits decoded, and
beside the count `kMaxPendingPerSender` bounds, `kMaxPendingCellsPerSender`
bounds the cells one sender's waiting messages hold together and
`kMaxPendingBytesPerSender` the payload bytes they carry — the two units a holder
keeps a value in, since a compact value may command the whole decode allowance
and a one-cell value may carry a megabyte
([bounds](bounds.md#what-one-senders-waiting-messages-hold)). The doors the host
opens on a contained sender's behalf ask those bounds before they decode
anything, so a sender with no room is refused in words and the host builds
nothing for it. The keepers of admitted values are bounded the same way, each by
the memory it may keep: the console's replies, a terminal's received and authored
values.

That claim is exactly this wide. It does **not** say all denial of service is
impossible, that all host work is bounded, or that host memory cannot be
exhausted through any API. Specifically still true:

- a large but in-budget value is still allowed to be expensive;
- channel buffers and service-specific state have their own, separate bounds —
  this one is the decoder's;
- application services must still validate their own semantic ranges;
- native in-process code is trusted and is bounded by nothing here.

Delegation is invocation-dependent: enforcement suites run under a delegated
cgroup scope (`tests/run-under-scope.sh`); a plain shell lands in the root
cgroup and the harness **fails hard** rather than skipping green.

## Tests

Suites `capabilities`, `host_questions` (the authority reader), `isolation`, `policy` (the enforcement halves execute
under the scope, with executed-count assertions so a green can never mean
"silently skipped").

### The granted-network positive control, and the endpoint it uses

The network case proves containment in two halves, and the second one is the
control that makes the first mean anything. Withholding `Network` must be *why*
the child cannot reach the network — not the machine having no usable network, not
a dead endpoint, not a broken probe, not a child that is muzzled whatever the grant
says. So an otherwise-identical child **with** `os_cap::Network` runs the same probe
against the same endpoint and must succeed.

**The endpoint belongs to the test.** Before either child is mounted, the case binds
a listener on `127.0.0.1:0` — the kernel picks the port, so nothing is reserved,
occupied, firewalled or guessed — and hands that port to the probe in the Ping's
`seq`. Both halves aim at it, so the only meaningful difference between them is the
grant:

```text
WITHOUT os_cap::Network   containment reports contained
                          connect() -> ENETUNREACH, before a SYN is ever sent
                          (its netns has no interface, so the verdict does not
                           depend on what is listening on the far side)

WITH    os_cap::Network   containment reports granted
                          connect() succeeds, one token byte goes down it,
                          and the test's own listener accepts and reads that byte
```

The positive witness is therefore **success**, not a particular kind of failure, and
both ends are asserted: the child reports that it wrote, and the listener reports
that it arrived. A handshake that cannot carry data is not counted as reach.

The granted child can reach a listener held by the test process because `Network`
granted imposes no network namespace at all — the child is in the test's own netns,
so that `127.0.0.1` is the same `127.0.0.1`. It does not get there by inheritance:
the exec boundary closes every descriptor but the control fd and the standard three
([three separate facts](#the-exec-boundary-three-independent-facts)), so a child
that reaches the endpoint reached it over the network.

#### Why the endpoint is the test's own

A probe that knocks on a closed port and expects `ECONNREFUSED` measures how the
*host* treats a closed port, not whether the child can reach the network, and some
hosts answer nothing. Under WSL2's mirrored networking mode a SYN to a closed port
outside the local ephemeral range is dropped and no reset comes back, so `connect()`
spends the kernel's whole retry budget — about two minutes at the default
`tcp_syn_retries` — and ends in `ETIMEDOUT`; a standalone C program with no Loom in it
does the same there. An endpoint the test opens and owns asks nothing of the host, and
on such a host the case runs in a fraction of a second.

If the network case fails, the two halves fail for different reasons and the
difference is the diagnosis: a contained child answering anything but `ENETUNREACH`
points at the network namespace, not the endpoint; a granted child that cannot connect
at all points at the grant or the endpoint, and the endpoint is inside the test.

Pinned in the `isolation` suite (`tests/test_isolation.cpp`), with the executed-count
assertions of `tests/enforcement_gate.hpp`.
