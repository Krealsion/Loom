# Published bounds — reference

Every deliberate capacity in the current system, in one place. A bound
refusing is visible (`Exhausted`, a named `TxnReason`, or a stated shed) —
never a silent drop.

**The named constants own the values, and each number here is held to its
constant.** `code_values` reads every marked number from the constant beside it and
fails when the two differ ([values the code owns](../../CONTRIBUTING.md#values-the-code-owns)).
A value computed in place, with no constant to name, is said as the code computes it
and held by review alone.

## Switchboard

| Bound | Value | Overflow behavior |
|---|---|---|
| `kMaxDeferredAnswers` | <!-- value kMaxDeferredAnswers -->1024<!-- /value --> | `Exhausted` refusal on the tap; the immediate answer right survives. The Loom's own bound, room for several working weaves each keeping the answers it owes (ANS-02) |
| `kMaxDeferredPerWeave` | <!-- value kMaxDeferredPerWeave -->64<!-- /value --> | answers one respondent keeps at once, under `kMaxDeferredAnswers`; refused as that is. A weave that keeps too many exhausts itself and nobody else, the hole Night Lab measured when the Loom's bound was the only one |
| `kMaxRelayPending` (the Weave Manager's, `zen/weave/relay.hpp`) | <!-- value kMaxRelayPending -->64<!-- /value --> | forwards one relay holds open. The Manager keeps each load's, reload's or list's answer while the door works, so a compile-time check holds this inside `kMaxDeferredPerWeave`; past it the oldest forward is shed, its kept answer let go, and its asker told `Released` (ANS-08) |
| `kJournalCapacity` | <!-- value kJournalCapacity -->1024<!-- /value --> | ring: older ticket outcomes read as `Pending`, exactly like unknown seqs |
| `kMaxPreparedReplacements` | <!-- value kMaxPreparedReplacements -->8<!-- /value --> | `CapacityExhausted` before anything is inspected |
| `kMaxRolesPerWeave` | <!-- value kMaxRolesPerWeave -->8<!-- /value --> | roles one weave is bound to at registration; a larger set throws `std::invalid_argument` and binds none of it (a load fails cleanly) |
| `kMaxPreparationBudget` | <!-- value kMaxPreparationBudget -->1024<!-- /value --> | larger requests refused at `begin` |
| `kMaxTerminalOutcomes` | <!-- value kMaxTerminalOutcomes -->16<!-- /value --> | oldest outcome dropped (evidence, not authority) |
| `kMaxJointOperations` | <!-- value kMaxJointOperations -->8<!-- /value --> | joint-publication records **live or unreleased** per bus; `Exhausted` at `begin`, nothing reused — a record is kept until its initiator releases it, so an initiator that never releases meets this bound and never another initiator's outstanding outcome ([joint publication](joint-publication.md#the-records-lifetime-and-release)) |
| `kMaxJointKeys` | <!-- value kMaxJointKeys -->4<!-- /value --> | keys one operation binds; `Exhausted` at `begin` |
| `kMaxJointOfferBytes` | <!-- value kMaxJointOfferBytes KiB -->64<!-- /value --> KiB | one offered value's serialized size; `TooLarge` at `offer` — a joint publication carries facts, not documents |
| `kMaxFences` | <!-- value kMaxFences -->64<!-- /value --> | fences held (open or settled, not yet released) per bus; a fenced send past it queues **nothing** and returns an invalid ticket — never an unfenced send in its place ([fences](messaging.md#fences-when-what-one-send-set-in-motion-has-been-dispatched)). Ids are monotonic and never reused |
| `kMaxPendingPerSender` | <!-- value kMaxPendingPerSender -->1024<!-- /value --> | one sender's own messages waiting on the bus. A further send is refused `PendingPerSender` on the tap and queues nothing; every other sender's waiting messages stay, in order. An answer is not counted ([MSG-01](../laws/messaging-laws.md#msg-01--single-threaded-fifo-non-reentrant)) |
| `kMaxPendingCellsPerSender` | <!-- value kMaxPendingCellsPerSender grouped -->262,144<!-- /value --> | the cells those same waiting messages hold together, each counted as a decode counts it (`loom::weigh`). A send whose value would pass it is refused `PendingPerSender`, as the count above refuses one, and queues nothing. Four whole values of `kMaxDecodedCells`, so one value of any admissible size always fits a sender with nothing waiting ([below](#what-one-senders-waiting-messages-hold)) |
| `kMaxPendingBytesPerSender` | <!-- value kMaxPendingBytesPerSender MiB -->64<!-- /value --> MiB | the payload bytes those waiting messages carry together — the `Text` and `Bytes` contents no cell count charges for, since a 1 MiB field is one cell. Refused as the cells are. The bytes a framed channel already lets one peer have in flight (`kMaxFrameLen`, `kMaxBacklog`), so a message of any size a transport can deliver fits a sender with nothing waiting |
| activation sequence | `INT64_MAX` | the door refuses further activations, naming the boundary; it does not brick |
| deferred-answer tokens | 2^64, monotonic | deliberately unguarded: process-local, never persisted, +1 per deferral |

Also structural (not knobs): one active replacement transaction per incumbent
*and* per candidate; one preparation conversation per transaction; one live
joint operation per claim key.

**What one sender may have waiting.** `pump_pending` bounds a turn, not the
queue ([MSG-09](../laws/messaging-laws.md#msg-09--a-dispatch-turn-can-be-bounded-without-bending-fifo)).
A weave that sends two messages for each one delivered to it would double what
is waiting every turn. The cap is per sender, so that flood refuses its own
next send and leaves every other sender deliverable. It is the same number as
`kJournalCapacity`: one sender's waiting speech is one journal window, and no
more. What is already waiting stays, in order — dropping the oldest would
discard a message somebody is owed — and the new send is what is refused.

The count is that sender's own speech: a directed send, a role send, a
publication's envelopes. A publication whose accepting recipients do not fit the
sender's remaining room is refused whole: nothing is queued, and the tap names
the bound once, so the same publication can be sent again. An answer is not
counted and is never refused here:
each one spends a right a delivery created, so answers cannot outgrow what was
delivered. A dispatch-refusal notice, a joint notice and a scheduled admission
are the bus's own acts. They are not counted, and this bound does not refuse
them. An unset sender is one sender, the host's, with a cap of its own.

### What one sender's waiting messages hold

**A count of messages is not a bound on what they hold.** The three bounds above
are one bound in three units, and only together do they say what one sender can
make the host keep, and owe it. A message waits as a decoded value, so the
queue holds what `kMaxDecodedCells` admitted — and a compact value may command
the whole of that allowance from a few dozen bytes
([the decode bound](#the-decode-materialization-bound)). The message count alone
would therefore bound that sender's structure at the count times one value's
worst, which is not a budget anybody set: it is the product of two bounds that
were each chosen for its own reason.

So each waiting message is also charged what its value holds, weighed in the two
units a holder keeps it in (`loom::weigh`,
[`<zen/gate.hpp>`](../../include/zen/gate.hpp)): its cells, counted exactly as its
decode counted them, and the payload bytes its `Text` and `Bytes` fields carry,
which no cell count charges for — a 1 MiB `Bytes` field is one cell and a
megabyte, so a bound on structure alone is no bound on memory. One sender's
waiting messages hold at most `kMaxPendingCellsPerSender` cells and carry at most
`kMaxPendingBytesPerSender` payload bytes together.

A send that would pass what that sender has left, in either unit, is refused
`PendingPerSender`, in words naming the bound, what waits and what was asked;
nothing is queued, and it may be sent again once some of what waits has been
dispatched. A publication is charged once for each accepter it reaches, since
each accepter's envelope holds the value and owes it a delivery, and one that
does not fit is refused whole as the count refuses one. Every other sender is
untouched, which is the whole point of a per-sender bound: a weave that keeps
too many exhausts itself and nobody else
([`kMaxDeferredPerWeave`](#switchboard) above).

**Four whole values of the decoder's bound, and a transport's worth of payload**,
so the largest value any boundary admits always fits a sender with nothing
waiting, and reaches four accepters at once; a sender of ordinary values meets
the message count first and never these. Both are spent as the queue is: a
message's cells and bytes are returned when it is taken for dispatch, so what a
sender may send next is what it is not already owed.

**Why the bus counts two units where a window counts one.** A waiting message
costs the host memory *and* work it owes that sender — a walk at the gate and a
delivery — and the walk is paid in cells, so the bus bounds cells apart rather
than folding them into bytes. A window of kept values owes nothing and only
holds, so it is bounded in one number, the memory it keeps
([the console's](#console-weaver-history)).

**A door that takes bytes asks first** (`Switchboard::pending_speech`, then
`PendingSpeech::room` and `refuses_now`): the host parses and admits a contained
sender's bytes before they are queued, so a sender whose room is spent is refused
before any of it is decoded — the refusal costs the host nothing it would have
built, and says so in its words. The library seam, an isolated child's `Emit` and
a bridge session's `Send` each ask, say the refusal on the tap as the bus says it,
and tell their sender the waiting bound
([capabilities](capabilities.md#work-the-host-does-on-behalf-of-a-contained-participant)).
A send whose own value does not fit can only be judged once that value exists, so
the bus is what refuses that one.

## Recorder (host working memory)

The one bounded surface here whose capacities are **not** fixed constants: a
recorder's retention is policy a host sets and may change at runtime, so the
values below are the published defaults rather than the contract. Everything
else about them follows the same doctrine as the console's windows — history, on
which nothing is owed, discarded oldest-first, and counted. See
[history](history.md).

| Bound | Default | Unit | What it bounds | Overflow behavior |
|---|---|---|---|---|
| `kDefaultLastN` | <!-- value kDefaultLastN -->1<!-- /value --> | records | **per shape**: the most recent observations of that shape | ring, its own budget per shape |
| `kDefaultRecentCapacity` | <!-- value kDefaultRecentCapacity -->4096<!-- /value --> | records | the shared recent-context FIFO | ring: oldest released, counted in `bounds().forgotten` |
| `kDefaultProtectedCapacity` | <!-- value kDefaultProtectedCapacity -->512<!-- /value --> | records | facts that must not compete with ordinary traffic (a refusal, a failed handler, a lifecycle transition, a policy change) | ring, its own budget |
| `kDefaultPayloadByteBudget` | <!-- value kDefaultPayloadByteBudget MiB -->1<!-- /value --> MiB | **bytes** | retained payloads, across all windows | oldest payload released; its METADATA is untouched |
| `kDefaultMaxPayloadBytes` | <!-- value kDefaultMaxPayloadBytes KiB -->64<!-- /value --> KiB | bytes | one payload | recorded as `TooLarge`; the metadata still stands |

A record is **stored once** and claimed by whichever windows want it, so the
total held is bounded by `recent + protected + Σ last_n` and a fact in three
windows costs one record, not three. It is released when the last window lets go.

**Why the payload budget is in bytes and the windows are in records.** Measured
on applications built on Loom, the two halves of the traffic rank differently: an
idle application's noise is 300 messages a second at 31–47 bytes each, while one
interactive canvas update is up to 2.75 KiB and about 90% of interactive bytes.
A single budget in entries bounds the wrong thing at one end or the other.

**"Protected" means it does not compete, not that it is permanent.** Its window
is bounded like every other and its releases are counted; a recorder that
promised indefinite memory in RAM would be promising a leak.

## Logger (durable record)

**Deliberately not bounded by a global budget**, and that is the one entry in
this document whose answer is "no number". A horizon shared with all traffic is
spent by whatever is loudest: at 8 MiB, an idle application's heartbeat fills it
in about three minutes, and a weave replacement an hour later would be silently
unwritable. So durable append is **uncapped** unless a per-shape `LogRule::cap`
says otherwise, and a shape that reaches its own cap stops and writes a record
saying so, so a cap can never be mistaken for an ending.

| Bound | Default | Unit | What it bounds | Overflow behavior |
|---|---|---|---|---|
| `LogRule::cap` | 0 (uncapped) | records | **one selected shape** | that shape stops; one `PolicyChange` record states it; every other shape is untouched |

The Logger holds **no records in memory** — only counters and its selection — so
"uncapped" is a statement about the file and never about RAM.

## Console (weaver history)

Both windows are **history**: past observations kept for inspection, on which
nothing is owed. That is what makes discarding the oldest legitimate here and
illegitimate for a backlog. They are shared by the in-process `ConsoleEngine`
and the client-side `RemoteConsole` -- the same two constants, the same window
type, so the local and remote weaver see the same horizon.

| Bound | Value | Unit | What it bounds | Overflow behavior |
|---|---|---|---|---|
| `kConsoleTapCapacity` | <!-- value kConsoleTapCapacity -->1024<!-- /value --> | bus events | the tap window (`ConsoleEngine::tap_`, `RemoteConsole::tap_`) | ring: oldest evicted, counted in `Console::evicted().tap` |
| `kConsoleBufferCapacity` | <!-- value kConsoleBufferCapacity -->64<!-- /value --> | received arrivals | the m1/m2/... reply buffer (`ConsoleWeave::received_`, `RemoteConsole::buffer_`) | ring: oldest evicted, counted in `Console::evicted().buffer`; its **label** then refuses |
| `kConsoleBufferBytes` | <!-- value kConsoleBufferBytes MiB -->32<!-- /value --> MiB | bytes of host memory | what those retained arrivals keep TOGETHER (`loom::ValueWeight::held_bytes`: their cells' slots and their payloads' bytes), so the window is bounded whole, in the unit it costs, and not at one value's worst times its count | the oldest are evicted, and counted, until the new arrival fits: exactly as at capacity, and its label refuses the same way |
| `kConsoleAskCapacity` | <!-- value kConsoleAskCapacity -->32<!-- /value --> | conversations held for a caller | the in-process engine's tracked conversations: still open, plus answered and not yet taken | **refuses** a new tracked conversation, never evicts — see below |

**A third bound, and it is deliberately not a window.** `kConsoleAskCapacity`
bounds what the console is *holding for a caller* — conversations still open, and
answers that have settled but have not been taken — not what it has *seen*. Nothing
is owed on history, so evicting its oldest entry is legitimate; a held conversation
is the opposite — dropping one loses a question somebody asked or an answer they
have not read — so a new tracked conversation is **refused at capacity and every
held one is left untouched** ([ANS-05](messaging.md#the-askers-own-book)). The send
still happens; what it loses is attribution, and `Submitted::ask == 0` says so
rather than handing back a handle that can never settle. Thirty-two is a
weaver's number: a person driving a console by hand does not hold dozens of open
questions, and `asks` lists them when they do.

**Holding is something a caller asks for, and then owes back.** A send holds
nothing unless its caller says `ConsoleTracking::Tracked`, and every send through
the frontend `Console` interface — `ConsoleUi`, `RemoteConsole` — is untracked: its
replies are history, and nothing accumulates however long it runs. A tracked
conversation spends its slot when it is opened and gets it back when the caller
takes the answer (`take_settled`) or forgets the conversation (`forget_ask`, which
cancels nothing at the far end). The bound is applied **when a conversation is
opened** because that is the only moment anything can still be refused honestly: an
arrival cannot be turned away without losing an answer, and evicting a held answer
would erase it before it was read. Counting open conversations alone would not bound
it: an answer leaves the book when it settles, so a frontend that composed and pumped
would keep every answer it was ever sent.

**An arrival is kept with its routing facts**, not just its payload:
`BufferEntry` carries the bus-stamped `sender`, the `correlation` the sender
named, and whether Loom attested it as an answer. The `Value` alone would leave
every consumer unable to tell an answer it had earned from a reply-shaped message
any participant may send.

**Why those two numbers.** The tap matches `kJournalCapacity` deliberately: one
tap entry is roughly one journal entry, so a weaver who can still *see* an
event on the tap can still *ask* the journal what became of it. The buffer is
sixteen times smaller because the unit is far heavier -- a `TapEvent` is a few
short strings, while a wire-arrived `Value` carries structure -- and it matches
`kMaxPendingDelivered`, the *pending* half of the same client-side reply path.

**The memory a window keeps is a budget, not an RSS guarantee** (as
[LIFE-07](../laws/lifecycle-laws.md) is not). `held_bytes` charges a cell the slot a `Value`
allocates per declared field and a payload its own bytes, while the heap also holds each nested
value's own object, and a value whose parts are shared holds one copy of what this counts at every
place it stands. Measured against a counting allocator: a value of `kMaxDecodedCells` cells whose
parts are shared holds 0.83x of what it is charged, and one decoded from bytes about 2x. What the
number is exactly is proportional to the structure and the payloads, which is what bounding needs.

**And a count of heavy things is why the buffer has a second bound.** One
retained value's structure is bounded by `kMaxDecodedCells` and its payloads by
`kMaxFieldBytes`, so sixty-four of them at that worst is sixty-four times a bound
nobody set for this window. `kConsoleBufferBytes` is what they keep together —
measured in the one thing a window of values costs, the memory its cells' slots
and its payloads' bytes hold, since a one-cell reply may carry a megabyte. It
evicts, and counts, exactly as the capacity does: nothing is owed on history,
which is what makes discarding the oldest legitimate here and illegitimate for a
backlog, and an evicted label still refuses and says it was evicted. The same
second bound, for the same reason, holds the terminal's value windows
([below](#terminal-session-one-participants-own-record)).

**Ownership / reset.** Host-owned and automatic: not a constructor parameter,
not configurable, not widenable by a message. There is no clear operation --
the reset is object lifetime, and a fresh console starts a fresh window with
both counters at zero. `evicted()` is therefore a statistic about *this*
window, never a lifetime total a later console inherits.

**Labels are identities, not positions.** `buffer_at(N)` answers for the reply
labelled `mN`; the retained range is `m(evicted+1) .. m(evicted+size)`. An
evicted label refuses and says it was evicted -- it never re-binds to whatever
reply now occupies that slot, so a reference a weaver wrote down either
still means what it meant or fails loudly. Eviction is visible without asking:
the tap and buffer panes carry it in their headings.

## Supplied host input (what `loom-host` reads before a command exists)

The console above keeps what the bus did; this is the step before it — the bytes of a
person's or a script's commands, read from stdin before any of them becomes a message. The
values, and the rules that apply them, live in
[`include/zen/host/line_input.hpp`](../../include/zen/host/line_input.hpp). They are **the same on every
platform**, by construction rather than by care: one platform-neutral waiting area,
`loom::host::HeldInput`, decides what a line is, what is too long, how much may wait and
what the end of input means, and the two platform readers (POSIX `poll`, the Windows reader
thread) only move bytes into it.

| Bound | Value | Unit | What it bounds | Overflow behavior |
|---|---|---|---|---|
| `kMaxCommandBytes` | <!-- value kMaxCommandBytes -->4000<!-- /value --> | bytes, line ending excluded | one command | **refused** where it stands (`LineInput::Status::TooLong`, with its input line number and first bytes): none of it runs — not shortened, not split — the rest of that line is discarded as it arrives, and the next line is read as usual |
| `kHeldInputBytes` | <!-- value kHeldInputBytes KiB -->64<!-- /value --> KiB | bytes | everything the reader holds for the host at once: finished lines not yet taken **and** the line still arriving | the reader **waits**, and resumes as the host takes lines; nothing is dropped, reordered, or counted against a lifetime total |

**A backlog, so bounded by waiting, never by discarding.** Every command a producer wrote is
owed to the host, in order, so the bound is applied by not reading: what the host has not
reached stays with its producer — a pipe's writer waits, a file stays on disk, a terminal
keeps what was typed — and a script of any length is read as fast as the host runs it. A
reader that moved everything into memory as fast as it arrived would hold a whole script: a
25.6 MB file of commands took about 37 MB before the host had run one.

**The only thing dropped is a line that was refused**, and it is dropped whole. Its rest is
discarded as it arrives instead of being held until its newline, which is what lets a line
that never ends cost nothing: the reader keeps reading and discarding, and the host keeps
serving the bus. Nothing of a refused line is ever handed out, so no shortened command and
no second half of one can run.

**Why <!-- value kMaxCommandBytes -->4000<!-- /value -->.** A Linux terminal in its ordinary (canonical) mode keeps only the first 4095
bytes of a typed line and drops the rest without a sign; a Windows console delivers a long
typed line whole (both measured, with typed lines up to 100,000 characters). A limit below 4095 means a line that terminal cut short is always refused and
never run, and one number on both platforms means a command either works everywhere or is
refused everywhere. It is still far above any command the host has — a `start` with a long
path is a few hundred bytes.

**Why <!-- value kHeldInputBytes KiB -->64<!-- /value --> KiB.** It must hold the longest unfinished command plus one read (<!-- value kReadChunkBytes KiB -->4<!-- /value --> KiB), so a
reader waiting for room can never be waiting for a newline it has no room to read; that is a
compile-time assertion beside the constants. Beyond that it only sets how much of a burst is
taken per wake-up, and one Linux pipe's worth is plenty. It counts bytes in one buffer, not
lines in a queue, so a flood of empty lines cannot hold more than its bytes say.

**How full it gets is not the contract.** A POSIX reader reads only when the host asks and
nothing is finished, so it rarely holds more than one read; the Windows thread reads ahead
until the area is full. Both stay within the limit, and `LineInput::held()` reports the
bytes held now and the most ever held, which is how `host_line_streams` and
`host_line_input` prove it on each platform with the same assertions.

**Ownership / reset.** Host-owned and automatic: not a parameter, not configurable. The
reset is the reader's lifetime. A reader that is replaced takes what it held with it — at
most `kHeldInputBytes` — and on a pipe or a file that can include part of a line, whose rest
the next reader then receives as a line of its own; the supplied host reads stdin with one
reader for its whole life.

## A host's one wait

A host that rests between turns waits on its sources once, on its dispatch thread
([`include/zen/host/reactor.hpp`](../../include/zen/host/reactor.hpp);
[the guide](../guides/running-loom.md#a-host-that-rests-until-something-is-ready)).

| Bound | Value | Unit | What it bounds | Overflow behavior |
|---|---|---|---|---|
| `kMaxWaitedHandles` | <!-- value kMaxWaitedHandles -->62<!-- /value --> | handles | everything one wait holds: a watched console's handle, what the host serves itself, and every held role's handles and descriptors, each counted once (a POSIX descriptor waited on for reading and for room to write is one) | the role whose claim would pass it is **not held**, in the order the host trusted its roles, and is told why (`loom.host.Waited`, `held` false); its source polls as it would with no host waiting |
| `loom-host`'s links (`kMaxLinks`) | <!-- value kMaxLinks -->8<!-- /value --> | links | the links one supplied host mounts, each in its one wait: its signal and, on POSIX, its socket. A compile-time check holds that the console, a full door (its signal, its listener and `BridgeServer::kMaxWeaverConnections` connections) and this many links fit in `kMaxWaitedHandles` | a boot plan's link row past it is **not mounted**, and the boot says so; the rows before it are |
| `loom-host`'s last answers (`kLastAnswerMs`) | <!-- value kLastAnswerMs -->1000<!-- /value --> | ms | how long a session host's end waits for its last answers to leave and for the client that asked for the end to go: the turns that deliver them, and the wait on the door's sockets until each is written (`BridgeServer::owes()`) and that client has closed, since reading the answer may take it one more request. An end asked at the console with nothing owed spends none of it | the host ends anyway, so a client that has stopped reading, or stays connected, cannot hold it open |

**Why <!-- value kMaxWaitedHandles -->62<!-- /value -->.** A Windows wait takes 64 handles, and the
host's takes two of them itself: the thread's message queue and the high-resolution timer that is
its deadline. POSIX's `poll` has no such limit, and keeps the same one, so a host holds the same
sources on both.

## Terminal session (one participant's own record)

A [terminal session](terminal.md) keeps a wide window of transcript entries and separate
narrower windows of authored and received values. All three are history, using
[`loom::BoundedHistory`](../../include/zen/bounded_history.hpp); none owns an outstanding
conversation. Keeping a submitted value cannot displace a received value.

| Bound | Value | Unit | What it bounds | Overflow behavior |
|---|---|---|---|---|
| `kTranscriptCapacity` | <!-- value kTranscriptCapacity -->256<!-- /value --> | transcript entries | `Transcript::entries_` -- a participant's own record | ring: oldest evicted, counted in `Transcript::evicted()` |
| `kReceivedCapacity` | <!-- value kReceivedCapacity -->64<!-- /value --> | received `Value`s | `Transcript::received_` -- the `rN` store the `$rN.field` syntax reads | ring: oldest evicted, counted in `Transcript::received_evicted()`; its **id** then refuses |
| `kReceivedBytes` | <!-- value kReceivedBytes MiB -->32<!-- /value --> MiB | bytes of host memory | what those received values keep TOGETHER (`loom::ValueWeight::held_bytes`) | the oldest are evicted, and counted, until the new value fits: as at capacity, and its id refuses the same way |
| `kAuthoredCapacity` | <!-- value kAuthoredCapacity -->64<!-- /value --> | submitted `Value`s | `Transcript::authored_` | ring: oldest evicted; `retained_value(observation)` then returns no value |
| `kAuthoredBytes` | <!-- value kAuthoredBytes MiB -->32<!-- /value --> MiB | bytes of host memory | what those submitted values keep together; its own budget, so keeping what was sent still cannot displace what arrived | as above |
| `kMaxOutstandingAsks` | <!-- value kMaxOutstandingAsks -->8<!-- /value --> | conversations | how many asks one participant will track at once -- the number the terminal hands its `loom::AskBook` | the next ask is refused LOCALLY; nothing is authored and the outstanding ones are untouched |

**`loom::AskBook` has no default capacity, and that is a bound too.** The number
above is the *terminal's* product decision, stated where that decision lives. The
reusable record ([`weave/ask_book.hpp`](../../include/zen/weave/ask_book.hpp))
takes its bound at construction and refuses a book with no room, so a number
invented in the substrate can never become every asker's limit by accident. What
the book does fix is the *policy*: at capacity the NEW conversation is refused and
the outstanding ones are untouched — never `loom::relay`'s shed-the-oldest, which
is right for a middleman and wrong for the participant whose own questions these
are.

**An entry is metadata; a received value is not.** An entry is a few short
strings and an id, so a session's worth of scrollback is cheap; a received
`Value` carries structure and payloads, which is why the store that keeps them is
four times smaller -- the same argument that made the console's reply buffer
sixteen times smaller than its tap. And because one value's structure is bounded
only by `kMaxDecodedCells` and its payloads by `kMaxFieldBytes`, a count of
sixty-four is not a bound on what sixty-four of them keep: each value window is
held to its own memory budget as well, so what it keeps is bounded whole
([the console's](#console-weaver-history) says why).

**Eviction cannot cost a conversation.** Outstanding asks live in the session,
never in the transcript, so evicting the visible `SUBMITTED` line for an ask does
not lose the fact that this participant is still waiting on it. Pinned in suite
`terminal`; it is the one place where "history may be forgotten" and "an
obligation may not" meet.

**Ids are identities, not positions**, exactly as the console's `mN` labels are:
`received(N)` answers for the message with that id, the retained range is
`(evicted, evicted+size]`, and an evicted id refuses *and says it was evicted*
rather than re-binding to a newer message. `retained_value(observation)` additionally requires
the exact transcript entry to remain: local prose and evicted entries or values return no value.
An observation belongs to its terminal instance, not a later instance under the same UI label.

**The vocabulary is deliberately unbounded**, and that is not an omission: every
entry is placed by the HOST at mount, so there is no traffic that can grow it and
nothing to evict. Everything untrusted traffic can grow is in the table above.

## Bridge (remote weaver)

What the component *is*, and what it trusts: [bridge](bridge.md).

| Bound | Value | Behavior |
|---|---|---|
| `kMaxWeaverConnections` | <!-- value kMaxWeaverConnections -->32<!-- /value --> | accept-then-shed, `declined_count()` visible |
| `kMaxHelloFieldBytes` | <!-- value kMaxHelloFieldBytes -->256<!-- /value --> | the longest claimed name or credential a Hello may carry; over it the connection is refused before the policy is asked -- a peer has earned nothing yet |
| `kMaxSettlingPerConnection` | <!-- value kMaxSettlingPerConnection -->8<!-- /value --> | settle-requested sends one connection may have waiting on their settlement; past it the Send is refused before the bus (`SendRefused`), and so is one the bus's `kMaxFences` cannot fence |
| `LinkWeave::kMaxOpenAsks` (the supplied host) | <!-- value kMaxOpenAsks -->16<!-- /value --> | crossings one link holds open at once; a new ask past it is told `refused` and every open one is untouched. Each open crossing holds a deferred answer, which counts against the link's own `kMaxDeferredPerWeave` and the Loom's `kMaxDeferredAnswers`, so a link keeps well inside both |
| `kMaxPendingDelivered` (client) | <!-- value kMaxPendingDelivered -->64<!-- /value --> | pending unknown-schema replies bounded, drained on `SchemaNone`. An **active backlog**, so it is bounded by refusal (a visible `BridgeRefused`), never by eviction -- dropping the oldest would discard an obligation |
| `kMaxPendingDeliveredBytes` (client) | <!-- value kMaxPendingDeliveredBytes MiB -->32<!-- /value --> MiB | the bytes those pending replies hold together, since each may be a whole frame: the reply buffer's own `kConsoleBufferBytes`, which they wait to join. One that arrives while none waits is held whatever its size, so any reply a frame carries can still be shown; past that, one that would carry what waits beyond the bound is refused the same way, a visible `BridgeRefused` naming the bound |
| `kMaxAbsentSchemas` (client) | <!-- value kMaxAbsentSchemas -->64<!-- /value --> | remembered `SchemaNone` answers; FIFO, oldest evicted. A **memo**, so eviction costs at most one repeated `Describe` -- and stops a host from growing the client one entry per novel unknown shape |

## Sessions and runs

What a session is, and who owns what in it: [sessions](../guides/sessions.md). Every bound here
refuses in words at the limit; none evicts anything a client is still owed.

| Bound | Value | Behavior |
|---|---|---|
| connections to a session host | 32 | the bridge's `kMaxWeaverConnections`, shared by clients and run workers |
| `SessionDoor::kMaxExpectations` | <!-- value kMaxExpectations -->32<!-- /value --> | run registrations held at once (expected, or admitted and still connected); past it `ExpectRun` is refused and nothing is registered. A registration leaves when its worker's connection ends, when its registrar forgets it, or when its registrar leaves the bus |
| `SessionDoor::kMaxRulesPerRun` | <!-- value kMaxRulesPerRun -->32<!-- /value --> | rules one run may ask to be granted |
| `SessionDoor::kMaxRunNameBytes` | <!-- value kMaxRunNameBytes -->64<!-- /value --> | a run name, of letters, digits, `-`, `_` and `.` only, so an established `run:<name>` is one plain token wherever it is printed |
| `session::kMaxHistoryRows` | <!-- value kMaxHistoryRows -->256<!-- /value --> | rows one `loom.history` answer carries; `truncated` says when more matched |
| `RunManager::kMaxActive` | <!-- value kMaxActive -->8<!-- /value --> | runs not yet final; past it Start is refused |
| `RunManager::kMaxRuns` | <!-- value kMaxRuns -->64<!-- /value --> | runs held in one lifetime, final or not; past it Start is refused until finished runs are released (their directories stay unless released with `remove`) |
| `RunManager::kMaxNotes` | <!-- value kMaxNotes -->32<!-- /value --> | notes kept per run; older ones are dropped and COUNTED (`notes_dropped`) |
| `RunManager::kMaxAsks` | <!-- value kMaxAsks -->128<!-- /value --> | a run's own account of its asks; the oldest leaves first and is COUNTED (`asks_dropped`) |
| `RunManager::kMaxArtifacts` | <!-- value kMaxArtifacts -->32<!-- /value --> | artifacts listed per run; one more is noted, not listed |
| `RunManager::kMaxPast` | <!-- value kMaxPast -->64<!-- /value --> | past lifetimes' records one `Past` answer carries, newest first |
| `RunManager::kMaxArtifactPage` | <!-- value kMaxArtifactPage MiB -->1<!-- /value --> MiB | the bytes one `ArtifactPage` carries; a read asking for more is answered this many |
| `RunManager::kMaxReadableArtifact` | <!-- value kMaxReadableArtifact MiB -->16<!-- /value --> MiB | the largest artifact read by message; a larger one is refused by its size, since every page reads the whole file again, on the manager's turn, to prove it unchanged |
| a run's inputs | 16 KiB of JSON | refused before anything is created |
| `kMaxPackages` / `kMaxToolsPerPackage` | <!-- value kMaxPackages -->64<!-- /value --> / <!-- value kMaxToolsPerPackage -->32<!-- /value --> | what one catalog and one package may name; the rest is a reported problem |
| `kMaxPackageFiles` / `kMaxPackageBytes` | <!-- value kMaxPackageFiles -->512<!-- /value --> / <!-- value kMaxPackageBytes MiB -->16<!-- /value --> MiB | what a package may hold: a snapshot is a copy |
| `Connection.MAX_OPEN` (Python client) | <!-- value Connection.MAX_OPEN -->256<!-- /value --> | conversations one Python session holds open; one more is refused before anything is sent. An ask that asked for settlement counts as open until BOTH its attested answer and its settlement have arrived |
| `tool.CLEANUP_SECONDS` (Python tool) | <!-- value tool.CLEANUP_SECONDS -->30<!-- /value --> s | a run's cleanup phase, after its ordinary work has ended however it ended. A tool may set its own (`ctx.cleanup_seconds`) before registering cleanups. **A budget checked, not a cap imposed**: it is read between cleanups and at the context's own wait points, so a cleanup blocked inside ordinary Python is not interrupted by it — `cancel --force` is the escape for that. What the budget leaves unattempted says so; nothing is recorded as done that did not finish |
| `wire.MAX_POLL_READS` (Python client) | <!-- value wire.MAX_POLL_READS -->1026<!-- /value --> | buffer-fuls one zero-timeout poll may take before returning what it has — one whole frame at `MAX_FRAME`, and a bound all the same |
| `wire.WRITE_SECONDS` (Python client) | <!-- value wire.WRITE_SECONDS -->30<!-- /value --> s | one whole frame's write. The channel sets it on EVERY send, so a preceding `read(0)` — which leaves the shared socket non-blocking on purpose — never decides how a write behaves. Backpressure from a live peer is waited on inside it; a peer that takes no more ends the channel, saying how much of the frame had already gone, and nothing is sent twice. Per channel (`Channel(..., write_seconds=...)`) |
| `RunManager::kShutdownObserveMs` | <!-- value kShutdownObserveMs -->2000<!-- /value --> ms | the WHOLE of a clean shutdown's budget for watching the execution GROUPS it just stopped actually go, so that a final `exited`/`killed` is an end the manager saw with a leader's exit code it read. Every stop is issued before any of it is spent, so a slow group cannot take the moment another run's stop was owed. **A budget for one observation, not a cap on the shutdown**: unspent time is not waited out, a group whose end is not seen in it is recorded `killing` (which promises no code, while any leader code read by then — including one this moment of watching was the first to see — is kept, and the record's note says whether there was one), and the POSIX reap in `ChildProcess::release` is a separate wait of its own |

## Observation relay

What a subscription is, and what each bound costs a subscriber: [observation](observation.md).
Every bound here either refuses in words or drops-and-SAYS; none makes a producer wait.

| Bound | Value | Behavior |
|---|---|---|
| `observe::kMaxSubscriptions` | <!-- value kMaxSubscriptions -->64<!-- /value --> | subscriptions one relay holds; past it `Subscribe` is refused |
| `observe::kMaxPerSubscriber` | <!-- value kMaxPerSubscriber -->8<!-- /value --> | held at once for one subscriber (every run on one link is ONE far subscriber); past it refused: release one first |
| `observe::kMaxShapes` | <!-- value kMaxShapes -->8<!-- /value --> | shapes one subscription names |
| `observe::kDefaultWindow` / `kMaxWindow` | <!-- value kDefaultWindow -->256<!-- /value --> / <!-- value kMaxWindow -->4096<!-- /value --> | numbered words standing unacknowledged per subscription. Past it an occurrence is dropped, COUNTED and said as a `Gap` before anything later; a `latest` shape keeps only its newest, which says how many it stood for (`coalesced`) |
| `observe::kMaxHeldBytes` / `kMaxHeldBytesPerSubscription` | <!-- value kMaxHeldBytes MiB -->64<!-- /value --> MiB / <!-- value kMaxHeldBytesPerSubscription MiB -->1<!-- /value --> MiB | the payload bytes a relay holds for `latest` shapes while windows are shut, in all, and each subscription's own share of it, never lent: one sender's byte room (`kMaxPendingBytesPerSender`), since the relay says everything it holds as one sender. A newest that does not fit beside what its subscription holds is dropped together with the one it would replace, COUNTED and said in the next `Gap`; a subscription whose window stands open holds nothing and is told occurrences of any size |
| `LinkWeave::kMaxWatches` (the supplied host) | <!-- value kMaxWatches -->32<!-- /value --> | far subscriptions one link holds in custody, subscriptions being made and those being released for a gone asker included; past it the `Subscribe` is refused before it crosses. A gone asker's subscription is released on the host's own turn, so abandoning subscribers does not use it up |
| `Subscription.max_pending` (Python client) | 2 × window, at least 64 | observations read here and not yet taken; past it they are dropped HERE and handed over as a local `Gap` with their count |
| `Connection.MAX_UNCLAIMED` (Python client) | <!-- value Connection.MAX_UNCLAIMED -->1024<!-- /value --> | words for a subscription not (yet) registered here — the relay's first words can arrive with its answer; past it the oldest are let go and counted (`stray_observations`) |

## Transport channels (framed byte channels)

Both framers -- the isolation `Channel` (parent side of an out-of-process Weave
host) and the portable `BridgeChannel` -- share these.

| Bound | Value | Scope | Behavior |
|---|---|---|---|
| `kMaxFrameLen` | <!-- value kMaxFrameLen MiB -->64<!-- /value --> MiB | one frame's payload | over-cap: the channel is marked `failed()` (send) / the framer fails cleanly, no over-read (receive) |
| `kMaxBacklog` | <!-- value bridge::kMaxBacklog,isolation::kMaxBacklog MiB -->64<!-- /value --> MiB | the **unsent** send backlog, and the unread receive buffer | `failed()` -- a peer that will not drain is contained, never allowed to block, hang or OOM the host |
| live send storage | < 2x the unsent backlog | the outbox buffer | not a knob: an invariant of the amortized prefix reclamation ([LIFE-07](../laws/lifecycle-laws.md)) |
| live receive storage | the unread/incomplete suffix | the inbox buffer | not a knob: the decoded prefix is erased at the end of every poll that decoded it |

The two caps overlap on the send side: since `kMaxFrameLen == kMaxBacklog`, a
single frame at exactly the frame cap already exceeds the backlog cap by its
5-byte header, so the largest frame that can actually be queued is
`kMaxBacklog - 5`. The per-frame check is therefore **masked** by the backlog
check for any one frame -- deliberate overlap, not a redundant guard: the frame
cap is what a *receiver* enforces on a length it was told.

Neither live-storage row is a capacity a caller can exhaust; both are statements
about what the channel is allowed to keep. They are bounds on *history*, and
that is the whole content of [LIFE-07](../laws/lifecycle-laws.md).

## Schema registry (bounded by claims, not by a number)

The one entry here with no constant, because the bound is a lifetime rather than
a capacity. A `Registry`'s population is *the schemas something live still
requires* — not every schema ever registered
([LIFE-08](../laws/lifecycle-laws.md#life-08--a-schema-is-retained-by-a-live-claim-never-by-having-been-registered),
[values-and-admission](values-and-admission.md#registry)).

| What retains a schema | Until |
|---|---|
| `register_schema(s)` | the Registry is destroyed (a claim with no end) |
| a weave's registration | its `WeaveRecord` is erased — accept-set, declared claim-set, state shape, and the shapes its grant *names* as sendable |
| a loaded artifact | its Kernel record is erased (`unload`, a reaped adapter, a throw on the way in) |
| a mounted child | its `Link` is erased (`unmount`) |
| a reload candidate | its `Manifest` goes out of scope — a refused candidate leaves nothing |

**Overflow behavior: none, because there is no cap.** A host that holds a
million live weaves has a million weaves' vocabulary; what it rules out is
growth from *history*. A long-running host that repeatedly loads and unloads
distinct shapes returns to its baseline.

**Reclaimed ≠ freed.** Removal is from *current lookup*. A `Value` owns its
schema strongly, `lookup` hands back a strong owner, and an older reader
snapshot keeps its own entries alive — so a schema may legitimately outlive its
Registry membership in memory. As with [LIFE-07](../laws/lifecycle-laws.md), the
bound is on what is *live and reachable*, never an RSS guarantee.

## Live inspection

What one poke may ask of a weave's state ([live inspection](../guides/diagnostics.md#5-live-inspection)).

| Bound | Value | Scope | Overflow behavior |
|---|---|---|---|
| `kMaxPokePathSteps` | <!-- value kMaxPokePathSteps -->64<!-- /value --> | the steps one path takes: a schema descriptor's own depth, `kMaxTypeDepth`, so no place in a state lies deeper than a path reaches | `zen.Refused`, naming the count; nothing is read |
| `kMaxPokeTreeEntries` | <!-- value kMaxPokeTreeEntries grouped -->8,192<!-- /value --> | the entries and withheld paths one tree read answers together | `zen.Refused` whole, naming the bound and the place, never a tree cut short; the reader reads a narrower path |

**Why that many leaves.** An entry is five cells of the answer and a withheld path one, so the
largest tree stays inside `kMaxDecodedCells` and crosses every gate on its way to its reader: a
compile-time check in `zen/weave/poke.hpp` holds the two together. A leaf's text is the state's
own, as large as the state holds it.

## The participants claim

What one reading of Loom's participants claim carries
([reading who is on the bus](capabilities.md#reading-who-is-on-the-bus)).

| Bound | Value | Overflow behavior |
|---|---|---|
| the table one reading carries | what one decode admits, `kMaxDecodedCells` cells, the claim's own fields with every row | refused whole: `whole` false, `count` says how many participants there are, and no row is given; never a table cut short, which would read a holder as absent |

**Why that bound.** A loaded reader receives the claim as bytes and admits them against its own
definition, so a table past what one decode admits would refuse there, in the reader, where nothing
says why. The bound is checked where the table is made, at each read, as `participants_now` weighs
it (`loom::decoded_cells`); a bus with many participants of many shapes each meets it, and one that
sheds participants is whole again at the next read.

## Gate / serialization

Depth and size caps make hostile input total (see
`values-and-admission` and the fuzz suite).

| Bound | Value | Scope | Overflow behavior |
|---|---|---|---|
| `kMaxBinaryDepth` | <!-- value kMaxBinaryDepth -->64<!-- /value --> | one nesting chain | `MalformedBytes` |
| `kMaxListCount` | <!-- value kMaxListCount pow2 -->2^20<!-- /value --> | **one** list | `MalformedField`, "list count exceeds cap" |
| `kMaxFieldBytes` | <!-- value kMaxFieldBytes pow2 -->2^28<!-- /value --> | **one** `Text`/`Bytes` | `MalformedField` (also capped by remaining input) |
| `kMaxDecodedCells` | **<!-- value kMaxDecodedCells grouped -->65,536<!-- /value -->** | **the whole decoded value**, and the whole live value the gate admits | decoded: `MalformedBytes`, "…exceeds the materialization budget…"; live: `TooLarge` |
| `kMaxTypeDepth` | <!-- value kMaxTypeDepth -->64<!-- /value --> | one schema descriptor's type | thrown refusal from `decode_schema` |

### The decode-materialization bound

**Wire-size limits bound serialized bytes. Decode-materialization limits bound
the trusted host structure those bytes may create. Neither implies
application-semantic validity.**

Serialized size and decoded structural size are different facts. A zero-field
`Message` has a zero-byte presence bitmask, so it costs no body bytes at all — a
list of them commands a host-side population unrelated to the input's length. A
compact value may legitimately represent many values; it may not command
effectively unbounded host work.

- **Unit** — one *decoded cell*: one `Cell`-sized slot the decoder
  materialises. One per **declared** field of every record it enters (a `Value`
  allocates exactly that many `std::optional<Cell>` slots, present or not), one
  per union it enters (a union's value holds one slot, its case) and one per
  element of every list it decodes. So a message of *n* fields costs *n*
  whether or not those fields arrive; a union costs one and what its case costs;
  a list of *k* elements costs *k*, plus whatever each element then costs. An
  open field's value costs what a value of its shape costs. `Text`/`Bytes` **payload** bytes are not
  counted — a 1 MiB `Bytes` field is one cell (its size is `kMaxFieldBytes`'
  business).
- **Scope** — one allowance per **top-level decode**, shared by every nested
  message, list, field and recursive helper. It is never reset per container, so
  two individually-modest lists cannot be summed past it. Schema descriptors are
  ordinary values and spend the same budget.
- **Boundary** — **inclusive**: a decode totalling exactly 65,536 cells is
  accepted; the first cell beyond it is refused.
- **When** — spent *before* the cells exist. A list charges its whole declared
  element count before building the first element. Exhaustion is a refusal, not
  an allocation regretted afterwards, and never a `std::bad_alloc` backstop.
- **Failure** — the ordinary parse-failure model: `admit()` returns a rejection
  with `ErrorKind::MalformedBytes` and a detail naming the budget. No partial
  `Value` escapes, none is admitted, no registry entry is derived from it, no
  message is delivered.
- **Ownership** — host-owned and automatic. Not a `parse()` parameter, not
  widenable by a message, grant, schema, or payload; changing it is a build
  decision. The decoder reads the installed declaration,
  `loom::kMaxDecodedCells` in `<zen/serialize.hpp>`, so a consumer sizing its own
  data against the allowance names that constant rather than copying the number.

65,536 cells is roughly 6 MiB of worst-case decoded structure — an order of
magnitude above the largest value any current consumer sends.

**The live gate keeps the same bound.** A value the bus delivers in process
never crosses bytes, so the gate counts it as a decode would — the same unit,
the same inclusive boundary — and refuses one past it with `TooLarge`: no live
value is larger than any boundary would re-admit. A nested value is immutable
and may be shared by many fields; it is counted at each place it stands, a
visit, so a value whose parts are shared many times over is bounded by the walk
it costs, and the walk stops at the bound. An in-process `Value` may still be
*built* larger; it is refused at the gate, before anyone is handed it.

## Handing a weave to another kernel

What one Kernel holds for handing weaves to and from others in the process
([kernel](kernel.md#handing-a-weave-to-another-kernel)), each value owned by
`include/zen/kernel/kernel.hpp`.

| Bound | Value | Overflow behavior |
|---|---|---|
| `kMaxOpenOffers` | <!-- value kMaxOpenOffers -->16<!-- /value --> | offers one Kernel holds open, released to or not; past it `offer_adoption` makes none and its offer comes back empty. Withdrawing one, or an adoption spending it, makes room |
| `kMaxGivenAwayKept` | <!-- value kMaxGivenAwayKept -->16<!-- /value --> | records `given_away` keeps of what each hand-over did with the giver's waiting envelopes, and `taken_in` of what came from another copy of Loom; the oldest goes first (a record, not authority) |

## A weave's making

| Bound | Value | Scope | Overflow behavior |
|---|---|---|---|
| `kMaxMakingWordsBytes` | <!-- value kMaxMakingWordsBytes -->1024<!-- /value --> bytes | the words one refused making writes into the host's sink (`include/zen/kernel/making_words.hpp`), in process and across the isolated pipe | the rest is cut, and the load's refusal says where |

## A boxed weave (`LOOM_ENABLE_WASM`)

What the kernel's WebAssembly backend holds a module to
([kernel](kernel.md#a-weave-built-as-a-webassembly-module)), each value owned by
`src/kernel/wasm_box.hpp`; `Kernel::containment(name)` says the memory, the steps, the time and
the reloads one boxed instance is held to
([the box](capabilities.md#the-box-a-weave-built-as-a-webassembly-module)).

An **entry** is one run of the module that the host starts, and what the first three rows are
each counted over. A delivery is two entries: the handling, and the state the weave says after it. A
reload after a trap is three more: the module's start, the weave's making and its revival. A
function a boxed weave provides is one entry for its whole run, its module's start included; when
a boxed weave's entry calls it, it has no entry of its own and runs on what that entry has left,
so an entry and every function it calls cost the host one entry together.

| Bound | Value | Scope | Overflow behavior |
|---|---|---|---|
| `kBoxStepsPerEntry` | <!-- value kBoxStepsPerEntry grouped -->200,000,000<!-- /value --> steps | the module's own instructions in one entry (Wasmtime's fuel), refilled at each. An import is the host's work and costs the module one step however long it takes | the instance traps: a delivery ends `HandlerFailed`, and the box revives a fresh instance from its last good state or quarantines it |
| `kBoxEntryMilliseconds` | <!-- value kBoxEntryMilliseconds -->2000<!-- /value --> ms | one entry on the host's steady clock, read at every import the module calls and nowhere between them | the instance traps at the next import it calls, as for its steps. A module that calls no import is ended by its steps alone |
| the box's memory bound: `kBoxDefaultMemoryBytes`, the grant's, or wasm32's own when lifted | as the next row | what the host holds of one entry's writes to its sinks, all together (a state, a description, a making's words, a function's answer and words), and of one reading or one call's answer kept for the module. A module holds each of these inside its own memory before it writes it, so a weave that writes each value once stays under the bound | a write past it traps the instance before a byte is copied; a reading past it is not kept, and traps the entry that asked for it |
| `kBoxDefaultMemoryBytes` | <!-- value kBoxDefaultMemoryBytes MiB -->64<!-- /value --> MiB | the module's linear memory when its grant names none; `ResourceLimits::memory_bytes` names another, and `unlimited_memory` lifts it to wasm32's own 4 GiB. A provided function's store has this much, whatever its weave's grant | the module's allocation fails inside it (`bad_alloc` in C++), and the module goes on |
| `kBoxLogBytes` | <!-- value kBoxLogBytes -->4096<!-- /value --> bytes | what the module writes to its standard output and error in one entry, said as one line on the host's standard error; and the most the box repeats of the runtime's words for one error or trap, or of one name in a refused import. Each is the module's to choose, so every byte outside printable ASCII is spelled out (`\n`, `\xNN`) and a backslash doubled | the rest is counted, and the line says how many bytes were dropped |
| `kBoxMaxNameBytes` | <!-- value kBoxMaxNameBytes -->4096<!-- /value --> bytes | one role or shape name the module hands a door, its terminator excluded | the instance traps, as for a span outside its memory |
| `kBoxMaxReloads` | <!-- value kBoxMaxReloads -->16<!-- /value --> | the reloads a box gives one instance after its traps, whatever larger budget its weave's own `LifecyclePolicy::max_reloads` names. They are spent and never given back | the next trap quarantines the instance; `Kernel::containment` says when the policy named more |
| `kBoxMaxModuleBytes` | <!-- value kBoxMaxModuleBytes MiB -->64<!-- /value --> MiB | the module file a box opens, judged while it is read and before anything is compiled | the open is refused, naming the bound; the host stopped reading there |
| `kBoxImportsNamed` | <!-- value kBoxImportsNamed -->8<!-- /value --> | the imports one refusal names, of those a box never grants | the rest are counted in the refusal |
| `kBoxModulesKept` | <!-- value kBoxModulesKept -->8<!-- /value --> | compiled modules kept after their last image closed, most recently opened first | the least recently opened is let go; opening it again compiles it again |

**What a box does not bound.** Each is a way a module can still cost its host, and where the
bound that would close it belongs:

- **Time between imports.** Steps count instructions, and an instruction's time is the
  runtime's: one entry's steps took 0.02 s as arithmetic in a loop, 0.07 s as an empty loop,
  1.3 s growing its memory by nothing, 2.7 s filling no bytes, and 6.7 s throwing an exception
  and catching it (measured once, on x86-64 Linux with the pinned Wasmtime, each as a loop of
  that one instruction). So a module that calls no import is ended by its steps in seconds, not
  in `kBoxEntryMilliseconds`. A clock that ends a module between imports needs the runtime's
  epoch counter and a thread to advance it, and the kernel starts no thread.
- **The import in progress.** The clock is read before an import runs, never during it: an
  import that has begun finishes. The host's work at a door has that door's own bounds, where
  this page gives them, and a native function a module calls is not bounded in time at all
  ([calls](messaging.md#calls-a-function-of-its-argument-alone)). Its time is the entry's all
  the same: an entry whose import ran long is ended at the next import it calls.
- **Compiling.** A module is compiled whole when it is first opened, in time and memory that
  grow with its size, and nothing ends a compile: `kBoxMaxModuleBytes` is its only bound. The
  imports are read from the file's bytes first, so a module importing what a box never grants
  costs no compile; one that imports nothing else is compiled before its version is read.
- **What the kernel keeps of an entry.** The box holds one entry's bytes to its memory bound;
  the kernel then holds what it was handed, a state or a function's answer, for as long as it
  needs it, under the bounds of whoever it gives it to.

## Isolation resource defaults (computed, no knob)

memory = RAM/8 (cap 1 GiB, floor 128 MiB) · pids = 512 · cpu_weight = 100.
`with_unlimited_memory()` removes the memory cap **alone** — no grant removes
`pids.max`, so no grant can license a fork bomb.

**Each dimension is imposed only where its cgroup-v2 controller is delegated
to this host**, and the attestation says so per dimension rather than implying
a cap nothing wrote: where the pids controller is absent, `pids.max` is unset,
the headline reads `FORK-BOMB STOP NOT ENFORCEABLE`, and a fork bomb is
bounded only by the host-wide pid limit. These numbers are what a *delegated*
leaf imposes — see
[capabilities § delegation](capabilities.md#delegation-is-what-makes-a-resource-cap-real).

## Packages built on Loom

A package publishes its own bounds, and this page does not copy them. Zengine's
Timer, for one, states its handoff and beat bounds in
[its timer-continuity reference](https://github.com/Krealsion/Zengine/blob/main/timer/docs/timer-continuity.md).

## Dispatch-refusal notices

No pending-send ledger is added. An envelope retains one extra unsigned scalar:
the opted-in author's incarnation. The existing life scalar supplies the other
half. A notice carries metadata proportional to the original authored identifiers,
never a copy of the original payload, and pins no deferred answer or conversation.

One refused envelope is consumed before at most one notice is appended. Thus
notice generation alone cannot increase the queue's envelope count beyond the
backlog it replaces. This bounds incremental growth, not the pre-existing
ordinary send queue. No arbitrary numeric notice quota is introduced.

If the sender disappeared, changed life/incarnation or closed its door, the
notice is disposable. Allocation failure or delivery-sequence exhaustion may
discard it while the original refusal retains its host evidence. There is no
persistence/eventual-delivery promise and no refusal-of-refusal chain.

AskBook optionally retains one scalar per existing bounded local ask. The
terminal adds one attempt scalar and one shared pointer per transcript entry;
authenticated refusal metadata is allocated only for refused receipts, retained
under kTranscriptCapacity. Its exact notice Value uses the existing received
window. Neither window retains the original refused payload. Transcript eviction
does not evict the separate pending ask; local forgetting removes that ask's
attempt binding, so late notices cannot settle a newer operation.
