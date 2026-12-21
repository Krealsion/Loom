# Messaging — reference

The Switchboard: the in-process bus every message crosses. Laws:
[MSG-01..12](../laws/messaging-laws.md), [ANS-01..07](../laws/answer-authority-laws.md).
Guide: [messaging](../guides/messaging.md).

## Dispatch model

Single-threaded FIFO. `send`/`publish` enqueue; a dispatch turn
(`pump_pending()` or `drain_until_idle()`) delivers, one envelope at a time,
non-reentrant — a handler's sends become *later* deliveries
([MSG-01](../laws/messaging-laws.md)). "Between two deliveries" is therefore a
real atomic boundary; the admission dispatch rides it.

**If a native handler throws**, the exception propagates out of whichever
dispatch turn was running to whoever called it — Loom does not swallow it, does not turn
it into a refusal, and does not terminate. What Loom guarantees is that it has
put its own temporary state back first: dispatch is not left looking reentrant,
and the finished delivery's answer authority is not left standing. The failed
envelope is consumed (never silently retried, and its ticket keeps reading
`Pending` — no outcome was recorded); anything queued behind it is delivered by
the next turn
([MSG-10](../laws/messaging-laws.md#msg-10--a-callback-that-throws-costs-the-delivery-not-the-bus)).
A `.so` weave is a different boundary: its exceptions are caught at the ABI seam
and never reach the Switchboard ([dynamic-abi](dynamic-abi.md)).

**The weave being dispatched cannot be removed under itself.**
`unregister_weave` refuses — `nullptr`, nothing mutated — for the exact weave
whose callback is running, on both the ordinary and the committed-activation
call, and works again the moment that callback exits
([LIFE-06](../laws/lifecycle-laws.md), [lifecycle](lifecycle.md#permanent-removal-and-the-active-callback)).
Removing a *different* weave mid-callback is untouched.

## The envelope and the delivery order

`Message{payload, sender, reply_to, correlation}` is what crosses; everything
that carries *standing* lives on the bus-private envelope (sender-life stamp,
answer-target expectation, preparation identity, admission payload,
provenance) — no wire form, no reachable constructor, overwritten by every
ordinary enqueue ([ANS-07](../laws/answer-authority-laws.md)).

A gated (weave-originated) delivery is judged in this order, each refusal a
distinct observable reason:

```text
1  sender life current?          SenderLifeEnded
2  seal boundaries               SealedSpeech (outbound) / NoSuchTarget (inbound disguise)
3  effective authority permits
   shape→target?                CapabilityDenied   (baseline union delegated,
                                                    read NOW — GATE-05)
4  role resolves?                NoSuchTarget
5  target alive?                 TargetUnavailable
6  answer-target still exact?    AnswerTargetChanged
7  accept-set door?              NotAccepted
8  the gate                      GateRefused (with the gate's error)
9  target not held?              ApplicationFailed (the target is held behind a
                                 joint-published claim it could not apply;
                                 nothing is delivered to it, a Poke included,
                                 until it is reloaded or removed)
```

Host/root sends (`Switchboard::send`, ungated) skip 1–3. Step 9 is a fact about
the **target's own state**, not the message: the target is alive and could not
apply a value the bus published under its claim
([joint publication](joint-publication.md#the-hold-and-diagnostic-access),
[SENSE-06](../laws/sense-laws.md)). Further reasons
exist: `ForeignAuthority` (an authority this Loom did not issue), `Exhausted`
(a published bound), `AdmissionRevoked` (a scheduled admission whose world
drifted — an admission refusal, not a message failure),
`RoleAuthorshipDenied` (a role-authorship request from a sender that does
not hold the role — refused at the *authorship* moment, before anything is
queued; see below), and `SeamUnresolved` (a loaded weave *addressed* something
with a shape this Loom has never heard of — rejected at the library/host seam
before routing, so no target was ever consulted; a publication addresses nothing
and is not refused for this, see [diagnostics](#diagnostics-and-the-seam)).

### The turn's time on a delivery

A delivery carries the turn's time and date when the host's wait began the turn it is dispatched
in: `mail.turn_ms()`, the host's steady clock then, for durations and deadlines, and
`mail.turn_date_ms()`, the calendar at that moment, for a person and a record. Every delivery of
one turn carries the same two readings, whatever its source. The bus writes them at dispatch, as
it writes the addressed role, so no sender sets them and no shape holds them. A dispatch call that
follows no wait carries none: a suite turning the bus by hand hands none, and one running its
host's loop on a `ManualClock` hands that clock's readings. A boxed or contained weave is handed
them only where its grant gives it time (`Grant::with_time`), and history keeps both with each
delivery ([the decision](../decisions/the-turns-time-on-every-delivery.md)).

## Addressing

- **Directed** — `send(WeaveId, msg)`.
- **Role** — `send_to_role(role, msg)`: resolved to the role's one holder *at
  delivery* ([MSG-04](../laws/messaging-laws.md) — destination, not authorship).
  Unheld role → `NoSuchTarget`, indistinguishable from an unknown id.
- **Publish** — every alive, unsealed, accept-matching weave at *enqueue*
  time, each delivery independently gated ([MSG-06](../laws/messaging-laws.md)).

### A weave holding several roles

Each role has one holder, and one weave may hold several
([MSG-13](../laws/messaging-laws.md#msg-13--a-weave-answers-to-the-set-of-roles-it-was-bound-to)).
They are bound when the weave is registered or loaded, as a set, all or none:
`register_weave(weave, grant, roles)`, `Kernel::load(name, path, roles)`, a boot
row's `roles`, the console's `start <name> <path> [role ...]`. An empty name, a
name twice, a held name, or more than `kMaxRolesPerWeave`
([bounds](bounds.md#switchboard)) refuses the registration and binds none of the
names. `roles_of(id)` answers what a weave holds now, in binding order.

A holder may leave one role at any time, `mail.release_role(R)`, and keeps the
rest; a host does the same with `Switchboard::release_role`, and a loaded
library's role is released through the control door (`ReleaseRole`), since the
dynamic ABI has no release. Traffic addressed to a released role is refused at
its turn, `NoSuchTarget`; its role claims end, as at removal; a prepared
replacement over the holder aborts, `RoleChanged`.

The weave's grant is one, whatever it holds: holding a second role lends it no
reach, and each statement it speaks as a role names that role
([role authorship](#role-authorship-role-authored-provenance)). Whether a
second role is right for a weave is its application's judgement; Loom keeps
the mechanism. A replacement moves one role, so it refuses an incumbent holding
several, in words, before anything moves ([prepared
replacement](prepared-replacement.md)).

Grants authorize by shape→target or shape→role
([reference/capabilities](capabilities.md)); authorization-by-role happens
*before* resolution, so an unauthorized sender cannot learn whether a role is
held.

## Sender-visible dispatch refusal

An ordinary native or in-process loaded weave opts in by **explicitly accepting
`zen.DispatchRefused` v1** (`loom::DispatchRefused`, in
`zen/weave/dispatch_refusal.hpp`). `AcceptMode::AnyRegistered` alone does not opt in.
The declaration is captured at authorship. Ordinary directed and role-addressed
sends participate, including verified role-authored sends; publication, answers,
preparation and lifecycle operations do not acquire this contract.

```cpp
// Add DispatchRefused to this weave's Accept<...> list.
attempt = mail.send_to_role("builder", Build{...}, correlation);
// Later, in on(const loom::DispatchRefused& refused, loom::Mail& mail):
if (!mail.dispatch_refused()) { return; } // shape alone is ordinary speech
if (refused.refused_attempt().seq == attempt.seq && attempt.valid()) {
    // This exact send was refused before the target handler was entered.
}
```

`Ticket::seq` from the four ordinary addressed send doors identifies the queued
attempt in this Loom, including across ABI v7. It grants no authority, needs no
journal lookup, and proves only enqueue. Zero means no queued identity. Sequences
are not reused: after the last unsigned 64-bit sequence, native enqueue throws
`std::overflow_error`; the loaded addressed seam returns a refusal. A callback
that could not queue has no later dispatch notice. Existing dynamic answer
success sentinels and publication return values are separate contracts.

A notice is **Loom's later attestation**, not an application answer:
`mail.dispatch_refused()` is true, `answers_ask()` is false, and neither an
immediate nor a deferred answer right exists. Ordinary sends strip provenance;
copying the same Message, shape, sequence, sender or correlation cannot mint this
fact. The in-process image shares native memory; this is supported-API authority,
not a memory sandbox. See [dynamic ABI](dynamic-abi.md).

The safe reasons are `CapabilityDenied`, `NoSuchTarget`, `TargetUnavailable`,
`NotAccepted`, `GateRefused`, and `ApplicationFailed` (the target is held behind
a joint-published claim it could not apply — the one a weaver most needs by
exact attempt). The existing dispatch owner decides; no handler has run. Sealed
candidates remain concealed. A denied send reports
`CapabilityDenied` regardless of the addressed target's state, even when the host
diagnostic's earlier seal check reports `NoSuchTarget`. Original host diagnostics
are retained. A notice includes no gate detail string or resolved role holder.

The notice carries the original shape/version, target **or** role, attempt, and
safe reason. The original unsigned correlation is on the delivery envelope.
`attempt` and direct `target` use canonical unsigned decimal text because the
value grammar's integer is signed; `refused_attempt()` and `addressed_weave()`
decode without truncation. Role addresses and shape names are carried whole.
The original payload and `reply_to` are not copied. The notice returns to the
actual author, never its reply address or a subsequent holder of its role.

Loom captures the author's life **and incarnation at authorship**, checks both
before generating a notice, and checks both again before delivering it. Death,
removal, revival or live replacement disposes the obsolete notice. This does not
change MSG-03: ordinary queued speech still survives live code replacement.

Caller correlations may be zero or reused. Match the returned queued attempt,
then the expected authored context, after authenticating the notice. A small
`AskBook::bind_attempt(id, seq)` / `match_attempt(seq)` helper keeps this scalar
on the existing local record; it sends nothing and authenticates nothing.
Binding rejects zero, rebinding and duplicate attempts. A consumer forgets only
the matching local operation; forgotten or ambiguous records must stay untouched.
A refused non-ask needs no AskBook to be reported.

At most one notice is appended to the ordinary FIFO after an eligible refusal.
`pump_pending()` leaves it for a later turn; no handler is re-entered. There is
no receipt persistence or eventual-delivery promise. A missing, dead, replaced or
closed recipient disposes the notice; rejecting it or failing in its handler
never generates refusal-of-refusal traffic. Allocation failure or exhausted
sequence space may drop a notice while preserving the original host refusal.
See [bounds](bounds.md#dispatch-refusal-notices).

**A notice names a record; the record's lifetime is the consumer's.** The same
discipline governs the two joint-publication notices, `zen.JointEnded` and
`zen.JointApplied` (`zen/weave/dispatch_refusal.hpp`): each is an ungated
wake-up to the exact initiator that began the operation, once per event, never
an authenticated outcome in itself. The initiator re-reads `joint_status` for the
bus's own record, and that record is **kept until the initiator releases it**
([SENSE-07](../laws/sense-laws.md)) — a queued notification is not consumption,
so a notice is never the last copy of an outcome. A forged notice meets a record
that says otherwise; a stale one, a record that says Missing.

**Absence proves nothing about delivery or success.** Handler failure, a
delivered-but-unanswered request, or a later released/invalidated deferred answer
right produces no dispatch-refusal claim. Malformed dynamic bytes, unresolved
dynamic shapes, refused role authorship and invalid deferred rights can fail
synchronously before ordinary dispatch begins. Timeout, cancellation, abandonment,
retry, authority requests and publication aggregation are separate capabilities.
The isolated pipe refuses a manifest requesting the notice door; its attestation
protocol is not extended. Wire-originated payloads cannot attest this fact.

## Role authorship (role-authored provenance)

A weave may **deliberately** author one statement in the capacity of a role it
currently holds ([MSG-07](../laws/messaging-laws.md)). The authoring surface is a
per-statement view:

```cpp
mail.as_role("matchmaker").send(player, MatchCreated{server});
mail.as_role("worker.a").send_to_role("dispatcher", JobDone{...});   // AS worker.a, TO dispatcher
mail.as_role("worker.a").publish(WorkerOpen{...});
```

Loom verifies membership at the **authorship moment** (`role_holder(R) ==
sender`, at enqueue) and stamps the fact as delivery provenance. The view
carries a role name and no authority — every emission re-verifies; it is
non-copyable with rvalue-qualified verbs, so the one-expression spelling is
the intended one. Raw `loom::Weave` authors use the underlying Bus verbs
(`role_send` / `role_send_to_role` / `role_publish`, role first,
ordinary parameters after).

The recipient reads the stamped fact off the delivery — no Switchboard
access, no role lookup, no payload field:

```cpp
if (!mail.authored_from_role("matchmaker")) { reject(); return; }
// mail.authored_role() — the exact role, empty for personal speech
```

Semantics, exactly:

- **Holding attaches nothing.** The same holder's `mail.send(...)` arrives
  with `authored_from_role(R) == false`; only the explicit act stamps.
- **Historical, immutable.** The fact means "the author held R and
  deliberately spoke as R *when the statement was made*" — later role
  movement never rewrites or clears it, and delivery never recomputes it.
  Current membership is `role_holder`'s question, a different one.
- **Refusal is loud and precise.** A sender that does not hold the role gets
  the invalid Ticket / `RolePublication{authored=false}`, `refusal` is
  `RoleAuthorshipDenied`, nothing is queued, and the tap shows that reason —
  never a downgrade to personal speech. A holder at any waiting bound —
  `kMaxPendingPerSender`, or what its waiting messages hold
  ([bounds](bounds.md#what-one-senders-waiting-messages-hold)) — gets an invalid
  ticket whose `refusal` is `PendingPerSender`, and the tap says that, not
  authorship. `RolePublication{authored=true, recipients=0}`
  is the different, honest fact of a role that spoke to an empty room.
- **Orthogonal to destination** (MSG-04): a role-authored send to another
  role preserves both facts — authored as `worker.a`, delivered to
  `dispatcher` — in separate representations end to end.
- **Not a super-grant.** Every role-authored delivery is still authorized
  against the sender's ordinary grant, and sender-life/seal/routing laws
  refuse independently — role speech from a dead life is `SenderLifeEnded`.
- **Unlaunderable.** Provenance has no wire form; every ordinary enqueue
  clears it, so a stored-and-resent Message is personal speech.
- **Orthogonal to answers/activations in representation**: the authored role
  is a second axis beside `answers_ask()`/`lifecycle_attested()`, so the type
  admits combined facts (no public door produces them; an answer's
  provenance never inherits the ask's role).
- **Dynamic parity** ([dynamic-abi](dynamic-abi.md); the role doors are in
  ABI v5 and later): the same authoring and reading surface works in a loaded
  weave, with the host verifying every request. Out-of-process weaves fail
  closed in both directions — the isolation pipe carries no attestation.

## Answers

A delivered request grants its handler **one** answer opportunity
([ANS-01](../laws/answer-authority-laws.md)):

- `mail.answer(msg)` — immediately, from inside the handler;
- `mail.defer_answer()` → move-only `DeferredAnswer`, spent later via
  `spend_deferred` by the exact incarnation that earned it — a *conversion* of
  the same one right ([ANS-02](../laws/answer-authority-laws.md));
- the recipient checks `mail.answers_ask()` — Loom's word that this delivery
  is THE authorized answer to a request it sent.

Kept answers are **bounded per respondent and per Loom**
(`kMaxDeferredPerWeave`, <!-- value kMaxDeferredPerWeave -->64<!-- /value -->, under `kMaxDeferredAnswers`,
<!-- value kMaxDeferredAnswers -->1024<!-- /value -->; [bounds](bounds.md)): a weave that keeps too many exhausts
itself and nobody else. Either overflow refuses visibly as `Exhausted` and the
immediate opportunity survives. **Work that is owed is held as the kept answer,
and progress is ordinary speech**: the asker of a build holds an open ask until
the build's result is its answer, so a replacement, a reload or the death of the
builder is something Loom can tell the asker
([asks](#asks-and-how-each-one-ends)). An acknowledgment followed by ordinary
later speech ends the ask `answered`, correctly, and leaves the real result a
promise nothing follows.

An answer is delivered only to the exact life+incarnation that asked
([ANS-03](../laws/answer-authority-laws.md)); correlations identify but never
authenticate ([ANS-05](../laws/answer-authority-laws.md)).

**`reply_to` / ordinary replies** — a `Message` carries a `reply_to` address a
responder may target with an ordinary send; `Mail::reply` sends there, or to the
stamped sender when the message names none, and a root send naming neither gets
nothing (the reply is refused `NoSuchTarget`). That reply is *ordinary speech*:
checked against the replier's own grant, with no provenance whether or not the
message was an ask, delivered to whatever occupies the address.
Across six [Night Lab](../evidence/night-lab.md) applications no natural use for an
ordinary reply appeared — every response wanted either an *answer* (provable) or a
*role send* (replacement-surviving). It is kept and documented, and rarely used.

### The asker's own book

An asker owns the record of what it is still asking. `loom::AskBook`
([`weave/ask_book.hpp`](../../include/zen/weave/ask_book.hpp)) is that record,
written once instead of per consumer: open a conversation and it hands back the
correlation to send and a small local id to hold it by; hand it an arrival's
correlation and bus-stamped sender and it says which — if any — of *your*
conversations that arrival settles.

```cpp
loom::AskBook asks{4};                       // the bound is the owner's; there is no default
const loom::AskOpened mine = asks.open(manager, loom::LoadWeave::zen_name, 1);
bus.send_as(self, manager, loom::Message(payload, self, self, mine.correlation));
...
if (const std::optional<loom::PendingAsk> closed = asks.settle(mail.correlation(),
                                                               mail.sender())) {
    // this arrival closed closed->id, and the record is still readable here
}
```

- **Both halves, and neither is sufficient.** The correlation says *which*
  conversation; the bus-stamped sender says the answer came from the weave that
  was asked. A correlation identifies and never authenticates
  ([ANS-05](../laws/answer-authority-laws.md)) — it is guessable by design — and
  the respondent you *are* waiting on is perfectly able to say something
  admissible about a different conversation.
- **An ask to a role cannot name its respondent**, because whoever holds the
  role at delivery is not knowable when you ask. `open_to_role` is that case
  said out loud; its record constrains the correlation and nothing narrower.
- **Recognizing and closing are two acts.** `match(...)` looks without removing;
  `settle(...)` closes and hands the record back, so a consumer never has to
  choose between reading its own bookkeeping and destroying it.
- **It interprets nothing.** No shape appears in that header. What an answer
  *means* — succeeded, refused, here is the value — stays with the consumer, and
  a conversation may be answered by any shape at all.
- **Outstanding means only "I asked, and no answer of mine has settled it."**
  Not that the respondent received it, owes an answer, or will ever reply. An ask
  sent through the ask door is also closed by Loom's word that it ended:
  `end(ended, mail)` closes the record a `zen.AskEnded` names by its bound
  attempt, and `end_all()` closes what a successor inherited, since its
  predecessor's asks ended with it ([asks](#asks-and-how-each-one-ends)). A plain
  send stays outstanding until the asker locally `forget`s it, which cancels
  nothing at the far end: there is no cancellation vocabulary, and no timeout.

**Who keeps one.** `loom::TerminalSession`, and `loom::ConsoleEngine`, which is
the weaver's own asking participant. The console's case is the sharpest illustration of why the pair is
needed: it is registered `AcceptMode::AnyRegistered`, and every artifact a host
admits may send `zen.Result` to anyone under the ordinary poke-answer baseline
([capabilities](capabilities.md#admitting-a-loaded-artifact)), so "the newest
entry in the reply window" is a value other participants can author at will. A
host that read it as its own answer would choose the subject of an administration
capability from a message a loaded artifact volunteered. Every correlation
the console stamps comes from that one book — `open()` for a tracked
conversation, `mint_correlation()` for an ordinary send — because a second
counter beside it could stamp a send with a number an open conversation is
already using.

The console opens a conversation only for a caller that asks it to
(`ConsoleTracking::Tracked`, or `Asked` to send it through the ask door, whose
ending is held for the caller as an answer is, so the slot never waits for an
answer that will not come), and that caller owns it: its slot stays spent until
the caller takes the answer or forgets the conversation, including after the
answer has arrived, so what the console holds is bounded by the book rather than
by how much traffic it has served ([bounds](bounds.md#console-weaver-history)).
A send through the frontend `Console` interface opens nothing.

`loom::relay` ([`weave/relay.hpp`](../../include/zen/weave/relay.hpp)) is the same
wall for the opposite role: a **middleman** forwarding somebody else's request and
relaying the answer back. The two are deliberately separate — a relay's record is
about the asker it answers *for* and sheds its oldest entry when full, while an
asker's book refuses a new conversation rather than drop one of its own.

### One role-addressed request

For one operation that already has a caller-owned correlation, include
[`zen/weave/role_request.hpp`](../../include/zen/weave/role_request.hpp) and keep a
`loom::RoleRequest` in the asking participant. It combines an ordinary typed role send with
the record of that exact attempt; it adds no authority or new wire protocol.

```cpp
loom::RoleRequest request; // image-local, alongside the operation's domain state
// In a handler; next_correlation belongs to this participant, not this helper:
request.send_to_role(mail, "service", MyRequest{value}, ++next_correlation);
// Or pass mail.as_role("my.role") for explicitly role-authored speech.
// In the corresponding answer handler:
if (request.matches_answer(mail) && valid_for_this_operation(answer)) {
    request.forget();
    apply(answer);
}
```

`send_to_role` returns false without sending if a request is already pending, preserving the
incumbent record. An invalid returned ticket also yields false. Exceptions from the ordinary
send still propagate. `pending()` means the caller has not forgotten its queued attempt;
it does not establish delivery, progress or completion. `attempt()`, `correlation()` and
`is<Request>()` expose the authored identity. Matching is read-only.

`matches_answer(mail)` requires Loom's authenticated answer provenance and the recorded
correlation. Use one correlation allocator across the participant's operations, including
any AskBook and ordinary sends. The helper mints no numbers and cannot correct collisions.
An answer's shape and payload meaning remain the handler's responsibility. Validate them
before forgetting, including any entry identity, revision or operation stage.

If the weave explicitly accepts `loom::DispatchRefused`,
`matches_refusal(refused, mail)` requires its authenticated provenance, the exact attempt,
role address, request shape/version and empty directed-target field. This is a dispatch
refusal, not an answer. Forget only when the owner has interpreted that outcome.

`ask_role(...)` is the same through the ask door, and `matches_ending(ended, mail)` is its
ending's match, on the same terms: Loom's provenance, the exact attempt, the role address
and the request's shape and version.

`forget()` changes local tracking only. A plain send's silence may remain pending forever; no retries,
timeouts or remote cancellation are implied. Role resolution, answer incarnation checks
and grants are the ordinary Loom mechanisms. Keep AskBook for a bounded collection of
conversations and its correlation allocation; RoleRequest is a single-attempt convenience
for a caller that already owns those decisions. It is not part of persisted weave state.

### Asks, and how each one ends

An **ask** is a directed or role-addressed send whose asker says it waits on an
answer ([ANS-08](../laws/answer-authority-laws.md)): `mail.ask(target, msg, c)`,
`mail.ask_role(role, msg, c)`, and the same on `mail.as_role(R)`. It is
authorized, routed, gated and delivered exactly as a send is, and the respondent
sees nothing new: `answer`, `defer_answer` and `spend_deferred` are its doors.
Loom then follows it with the records it already keeps -- the envelope while it is
queued, the answer right while the handler runs, the kept answer after -- to its
answer, or to one `zen.AskEnded` (`zen/weave/ask_ended.hpp`), sent by Loom to the
exact life and incarnation that asked.

The asker must accept `loom::AskEnded`: an ask from a weave that does not is
refused at the call, its Ticket invalid with `AskEndedNotAccepted`, nothing
queued and the refusal on the tap, so no ask's end has nowhere to go. Keep the
Ticket: the ending names it.

| stage | reason | where it is told |
|---|---|---|
| `queued` | `CapabilityDenied`, `NoSuchTarget`, `TargetUnavailable`, `NotAccepted`, `GateRefused`, `ApplicationFailed` | the ask was refused before any handler, for one of the reasons `zen.DispatchRefused` says |
| `queued` | `AskerSealed` | the asker was retired before its ask was delivered |
| `delivered` | `Unanswered` | the handler returned with the right neither spent nor kept |
| `delivered` | `HandlerFailed` | the handler did not finish; told before its exception reaches the host |
| `deferred` | `Released` | the respondent let its kept answer go |
| `deferred` | `RespondentReplaced` | new code was committed behind the respondent's id |
| `deferred` | `RespondentRemoved`, `RespondentDied` | the respondent was removed, or died; `RespondentRemoved` too when the respondent or the asker left for another kernel's bus ([handing a weave](kernel.md#handing-a-weave-to-another-kernel)) |
| `deferred` | `RespondentRetired` | the respondent was retired at an admission, where a sealed weave's answer cannot leave |
| `answered` | `AnswerRefused` | an answer was made, and Loom refused to deliver it |

```cpp
void on(const loom::AskEnded& ended, loom::Mail& mail) {
    if (!mail.ask_ended()) return;                    // the shape alone is ordinary speech
    if (auto mine = book_.end(ended, mail)) {         // by the exact attempt
        if (ended.never_delivered()) retry(*mine);    // `queued`: it reached no one
        else decide(*mine, ended.stage);              // it may have been half done
    }
}
```

- **How far it got is what makes a retry safe.** `queued` reached no handler;
  every later stage may have been half done, and the asker decides.
- **It grants nothing**: no answer right, immediate or kept. It carries the ask's
  attempt, address as addressed (never a role's resolved holder), shape and
  version, and the ask's correlation on its delivery; never the payload, the
  reply address or a gate's detail.
- **Once.** An ask ends exactly once: its answer, or one notice. An asker whose
  own life or code changed is told nothing -- the exact asker is gone -- and a
  notice that could not be made is dropped, the ending staying on the tap.
- **Its edges.** A plain send is not followed (it keeps `zen.DispatchRefused`), nor
  is work promised in ordinary words, nor a live respondent that has not answered:
  Loom has no clock. The isolation pipe cannot carry the notice, so an isolated
  image cannot ask ([known seams](known-seams.md)).

`loom::TerminalSession` sends its asks through this door and says `ENDED` with the
stage and the reason; `loom::ConsoleEngine` does for an `Asked` conversation. Loom's own
control door and Weave Manager answer through the answer right, the Manager keeping it
while the door works, so an ask to either ends answered or is told its end
([kernel](kernel.md#answers-from-the-control-door-and-the-weave-manager)).

### Substrate answer attribution

The four `zen.Poke*` doors and `zen.DescribeAccepted` use the authenticated answer door when
the reply address is the request's stamped sender (including an omitted `reply_to`). The
answer remains subject to the respondent's grant and the requester-incarnation check. A role
asker checks `answers_ask()` before using `AskBook::settle`; `open_to_role` cannot authenticate
a respondent by correlation alone.

An explicit `reply_to` naming a different participant remains ordinary, grant-checked speech
to that address, without answer provenance. A root request naming neither sender nor reply
address has no reply. One ask earns one answer. An answer is itself a delivery and may be
answered in turn, as a new conversation that proves nothing about the ask before it; a refused
answer attempt is never silently retried as ordinary speech.

This behaviour lives in the authoring headers, not in the ABI: rebuild an artifact compiled
against older headers before relying on its substrate replies to settle a strict asker.

## Calls: a function of its argument alone

A weave may call a function another weave provides, inside its own handler, and
have the answer or a refusal before the handler goes on
([MSG-14](../laws/messaging-laws.md#msg-14--a-call-is-a-function-of-its-argument-alone)).
The function is handed its argument and nothing else: never its provider's
instance, never a bus, never a claim. No handler runs and nothing is delivered,
so a call nests no delivery ([MSG-01](../laws/messaging-laws.md#msg-01--single-threaded-fifo-non-reentrant)).

```cpp
// The provider: one function per input shape, static, so it reaches no instance.
class Arith : public loom::WeaveBase<Arith, State, loom::Accept<>, loom::Emit<>, loom::Claims<>,
                                     loom::Provides<Add>> {
public:
    static Sum provide(const Add& add) { return Sum{add.a + add.b}; }
};

// The caller, granted Grant::allow_call("arith", "Add", 1).
void on(const Work& w, loom::Mail& mail) {
    loom::Called<Sum> r = mail.call<Sum>("arith", Add{w.a, w.b});
    if (r) { use(r->value); } else { say(loom::name_of(r.refusal()), r.words()); }
}
```

The call names the role that provides the function and the argument, whose
shape names the function: one input shape names one function of a provider,
and a second is refused at registration and at load. The role resolves to its
holder at that moment, as a send to the role does, so a provider replaced
between two calls answers the second with its successor's code; nothing is held
between them. The argument is admitted at the function's input shape and the
answer at its output shape, which must be the shape the caller asked for: a
provider cannot hand back a value the caller's shape does not admit. A call
needs a call rule, absent by default; no send or observe rule is read for one
([a call rule](capabilities.md#a-call-rule)). A caller that needs a provider's
state reads its claim, under its own observe rule, and passes it in.

Every way a call ends without an answer is its own word (`loom::CallRefusal`),
in the order they are decided:

| refusal | what it means |
|---|---|
| `NotOffered` | this bus has no call door: an isolated child's, or a library's on a host table built before the door |
| `NotAuthorized` | the caller's grant has no call rule for the role and the input shape; asked before the role is resolved, so the caller learns nothing of who holds it |
| `NoHolder` | nobody holds the role now |
| `Isolated` | the holder runs in an isolated child: a call does not cross the pipe |
| `Linked` | the holder is a link to another host: a call does not cross a link, and a far function is asked by message |
| `NotProvided` | the holder provides no function from the argument's shape to the shape asked for |
| `ArgumentRefused` | the gate refused the argument at the function's input shape; the function never ran |
| `Failed` | the provider's code threw, trapped, ran out of its steps or its time, or wrote no answer, with its words |
| `AnswerRefused` | the gate refused the answer at the output shape |

**"Pure" is imposed in a box and asked of native code.** A boxed provider's
function runs in a store made for the call and dropped after it, with every
door refusing: it can reach no weave, its own included, and keep nothing
([the box](capabilities.md#the-box-a-weave-built-as-a-webassembly-module)).
Its run is one entry of the box's bounds
([bounds](bounds.md#a-boxed-weave-loom_enable_wasm)); called by a boxed weave
it runs on the steps and the time its caller's entry has left, and what it
spends is spent of that entry's, so a function that uses them all ends its
caller's delivery with it. A
native function shares the host's process: it is static and handed nothing, and
every host door refuses while a loaded image's function runs, so a table it kept
from an earlier delivery reaches nothing; but nothing stops native code writing
its own memory, and a grant bounds what code says, never what it touches. A
native function's time is not bounded, as a native handler's is not.

**The tap tells each call and how it ended**, as `EventKind::Called`, inside the
caller's delivery (its `seq`) and before that delivery's own event: an observer
told a handler finished has been told first of every call inside it that failed.
A failed call is the caller's to treat: its handler goes on, and its delivery
ends as the handler does. History keeps no record of a call, and a bridge
session's tap does not carry one.

**Across the seam** a loaded weave calls and provides as a native one does, a
boxed one too; the isolation pipe and a link carry no call, each refused by name
([the call door and the provide slot](dynamic-abi.md#the-call-door-and-the-provide-slot)).
[Decision](../decisions/a-call-is-a-function-of-its-argument-alone.md).

## Self-description — what may be said to this weave

**Ask the target.** Every woven weave (`WeaveBase`) carries a fifth substrate
door beside the four `zen.Poke*` ones:

```text
zen.DescribeAccepted {}          ->   zen.AcceptedShapes { referenced?, accepted }
```

The request is **fieldless and addressed to the target**, because the envelope
already names who is being asked and the target owns the answer:
`send_to_role("zengine.timer", DescribeAccepted{})`. There is no directory
service, no `role` field, no `WeaveId` lookup, and no registry enumeration
anywhere in the path — Loom has no way to enumerate schemas, and this does not
add one.

The answer is built from `Weave::accepted_schemas()` — **the same vector the
Switchboard captured as this weave's doors at registration**, which is what
every delivery is matched against. One store, read twice; there is no second
acceptance list that could drift from the enforced one.

**Two lists, and the difference is load-bearing:**

| Section | Is | Is not |
|---|---|---|
| `accepted` | the ROOTS — the `(name, version)` shapes that may actually be SENT to this target, in the target's own declaration order | filtered, categorised, or ranked. It is the raw accept-set, so it mixes commands, replies a relay accepts, notifications and the substrate doors; Loom encodes no direction metadata and this invents none |
| `referenced` | the transitive structural CLOSURE the roots nest, in post-order (a schema's own references first), deduplicated by (name, version). Optional; absent means nothing nested | sendable. A dependency is present only so a root can be understood |

The closure is not decoration. `zen.ShapeDesc` names a nested shape by
`(name, version)` and `decode_schema` resolves that against a dependency
`Registry`, so a consumer handed only the roots **cannot decode a root that
nests anything** — measured, not assumed. Shipping the closure in post-order is
what makes one round trip self-sufficient for a stranger that never compiled
against any of these shapes. A shape that is genuinely both a root and a
dependency appears in both lists; re-registering it is identical and therefore a
no-op. Consumer side: `decode_accepted_referenced` then `decode_accepted_roots`
(`zen/weave/describe.hpp`), over `zen.ShapeDesc` as the manifest uses it — no second
descriptor format, and `zen.Manifest` is untouched.

**The answer includes the question.** A target genuinely accepts
`zen.DescribeAccepted`, so it says so. That terminates: the request is
fieldless, so it names no dependency and describes nothing that describes it
back.

**Three properties worth stating out loud:**

- **Discovery is an ordinary gated message.** Permission to ask target X about
  its vocabulary *is* an ordinary `SendRule` for `(zen.DescribeAccepted, 1)` to
  X or to X's role. Nothing is auto-granted globally, there is no new authority
  type, and the answer is an ordinary gated send from the target — a weave
  mounted without `allow_describe_answers` is `CapabilityDenied` at delivery,
  visible on the tap, exactly as an ungranted poke answer is.
- **Knowing a door exists is not permission to walk through it.** Receiving
  `StartTimer v1` in the answer confers nothing toward sending it; the composed
  message is refused by the ordinary gate like any other. Asking one target
  confers nothing toward another.
- **The answer is a SNAPSHOT** — what this target accepted when it answered, and
  specifically the holder that answered, since `send_to_role` resolves at
  delivery. It is not live: there is no subscription, no invalidation, no
  arrival/departure notification and no polling. If the role is swapped
  afterwards the snapshot is stale, and that is honest rather than a defect.

**A self-describing weave cannot be `AcceptMode::AnyRegistered`.** The wildcard
widens the door set on the Switchboard's side, where the weave cannot see it and
so cannot describe it; the two are refused together at `register_weave` rather
than left to produce a truthful-looking understatement. So self-description is
available exactly for finitely-declared accept-sets. Every wildcard weave in
Loom (the console, the bridge's connection proxy) is a raw `loom::Weave` that
carries no substrate doors at all, so nothing is narrowed by this.

## Observation

`add_observer` taps every delivery/refusal/lifecycle event (`BusEvent`, with
diagnostic life/incarnation fields on the relevant refusals). The journal
retains the last `kJournalCapacity` (<!-- value kJournalCapacity -->1024<!-- /value -->) delivery outcomes by ticket
(`outcome(Ticket)`); older entries read as `Pending`, exactly like unknown
seqs. Every `WeaveBase` weave answers the Poke doors *by message*: a field reads
unless `ZEN_HIDE` holds its value back and is written only where `ZEN_EXPOSE`
opts it in, and the answers leave only where its grant allows them
(`allow_poke_answers`). Version 1 of `zen.PokeRead`, and `zen.PokeWrite`,
read and write one scalar field (`Int`, `Float`, `Text`, `Bool`) and refuse the
rest by kind. Version 2 of `zen.PokeRead` reads a place inside the state by its
path, through lists, nested shapes and unions, answered by a `zen.PokeTree`
that names every hidden field below that place and says nothing of its value
([live inspection](../guides/diagnostics.md#5-live-inspection)). An
optional scalar field (a `std::optional` member) reads as its value, or is
refused as absent when it holds none; a write gives it a value, and no write
makes it absent again: `zen.PokeResetState` restores the state's declared
default, which is absent unless the member's initializer gives a value.

**What a `BusEvent` carries, and what each field is NOT:**

| Field | Is | Is not |
|---|---|---|
| `seq` | the delivery's identity on this bus | 0 on a lifecycle event, which is not a delivery |
| `sender` / `target` | the bus's own stamp, and the RESOLVED recipient | anything the sender chose |
| `addressed_role` | the role the sender NAMED, resolved to `target` at dispatch | the role the sender spoke as — that is `authored_role` |
| `correlation` | the number the sender put on the conversation | authority of any kind ([ANS-05](../laws/answer-authority-laws.md)); 0 is both "none stated" and a legal choice |
| `dispatch_parent` | which delivery was being dispatched when this one was ENQUEUED | causality. An async observation names the delivery that *drained* it — a timer beat, say — not the request its operation belongs to |
| `handler_elapsed_ns` | how long the handler held the one mind, on the steady clock | a time. Loom stamps no message with a clock reading; this is one call's elapsed measure and is 0 wherever no handler ran |
| `payload` | the complete admitted `Value`, **valid only during the callback** | durable. It points into a `Message` that dies when the delivery returns; a retainer must copy or serialize inside the callback |

`EventKind::HandlerFailed` is a fourth delivery kind beside `Delivered` and
`Refused`: the handler was entered and did not complete
([MSG-10](../laws/messaging-laws.md#msg-10--a-callback-that-throws-costs-the-delivery-not-the-bus)).
It carries no reason, and the journal records no outcome for it.

A bounded, structured, host-side consumer of all of this ships with the Loom —
see [history](history.md).

An observer may **subscribe or unsubscribe from inside a notification**
([MSG-11](../laws/messaging-laws.md#msg-11--every-event-has-its-own-view-of-the-tap-list)).
Each event fixes its recipients at entry, so one added during an event joins at
the *next* one; one removed during an event does not hear it, which is what makes
the `remove_observer`-in-a-destructor idiom safe. An observer that throws
propagates to whoever was pumping and stops that event's remaining
notifications; it is never silently swallowed.

Senders do not otherwise observe delivery fate
([known-seams](known-seams.md#sender-cannot-observe-send-fate)).

### Diagnostics and the seam

A rejection Loom performs is observable somewhere Loom owns
([MSG-08](../laws/messaging-laws.md)). The dynamic seam admits a loaded weave's
bytes host-side *before* routing; when that fails nothing is queued, so no
delivery-time refusal can report it. Those rejections get a seq, a journal
slot and a tap event — `SeamUnresolved` for an unresolvable claimed shape,
`GateRefused` (with the gate's error) for bytes that fail the gate — carrying the
**claimed** (name, version), the sending artifact, and a target *only where one
was actually named*. A publication names none; a role is a slot resolved at a
delivery that never happened. Nothing is manufactured. A role door does report the
**role**, which the library stated and the seam was handed: an address, beside an
invalid target, and never a resolution.

**An unresolvable PUBLICATION is not one of these.** Being unheard is what a
publication into a world with no listeners *is*, on either tier: an accept-set is
claimed in the registry for its weave's whole life and fanout selects by that same
(name, version), so a shape that does not resolve has no accepter and the
publication reached zero recipients — exactly what a native `publish` does
silently. What still refuses is a publication whose shape resolves and whose bytes
fail the gate: there a real accepter was denied real bytes.

These are immediate seam rejections: no queued-attempt ticket is returned, and
no later dispatch-refusal notice follows. ABI v7's ordinary addressed callbacks
return real attempts when they enqueue; see
[sender-visible dispatch refusal](#sender-visible-dispatch-refusal) and
[dynamic ABI](dynamic-abi.md) for that contract. The host diagnostics add no
future, retry or dead letter. Without them a loaded weave's refused emission would
vanish while the identical native send refused loudly; and a publication nobody
hears is not reported, because an ordinary quiet startup would then look like a
failure.

## Two dispatch turns, and the call site says which

Nothing runs until a host asks for a dispatch turn, and there are exactly two to
ask for ([MSG-09](../laws/messaging-laws.md)):

| | bound | newly enqueued work | you must pick |
|---|---|---|---|
| `pump_pending()` | `pending()` at entry | waits for the next turn | nothing |
| `drain_until_idle()` | until the queue is empty | dispatched in the same call | nothing |

**`pump_pending()` is the ordinary host-loop operation.** It dispatches exactly
the backlog present at entry, returns how many it made, and hands control back:

```cpp
while (serving) {
    poll_sockets();
    bus.pump_pending();     // exactly the backlog that was waiting; control returns
}
```

The snapshot is a **work boundary, not a quota**: the backlog you walked in with
is processed in FIFO order, and a handler's own continuation lands behind it. So
a busy bus clears its whole backlog in one turn while a self-re-arming producer
still cannot hold the turn open.

**`drain_until_idle()` keeps going until nothing is queued** — and work a
handler enqueues during the call belongs to the call, so the queue empties only
when the participants themselves stop producing. It is the right call for a test
or script that wants everything settled before it asserts, for a one-shot
bootstrap, and for a host whose *entire program* is the bus and whose exit is
`stop()`.

It is also **unbounded by contract**, and the name is where that is said. A
perpetual in-process service — a repeating Timer re-arms itself inside its own
handler — means the queue never empties and the drain never returns. That is the
correct answer to the question asked, not a defect: quiescence in a world that
will not become quiescent does not exist, and Loom will not invent a turn budget
or a deadline to pretend otherwise.

**The names carry that difference deliberately.** There is no `pump()` and no
`run()`: to an ordinary C++ reader either reads as the bounded turn, and a
first-contact host that reached for one expecting control back would never get
it. The bounded turn has the plain name, and the drain says what it does.

There is no numeric turn budget either: sizing one means knowing the producer's
rate, and a budget small enough to bound a turn throttles a busy producer (64
slowed a timer-driven application seventeen-fold) while one large enough not to
throttle is drain-to-empty again. If you want a hard cap on work per turn, bound
it in your own loop — Loom will not pretend it can pick the number for you.

Both are counts, never deadlines; FIFO is untouched; `stop()` ends either turn
early and the return value reports what actually happened.
`BridgeServer::set_bounded_dispatch()` exposes the policy, defaulting to
drain-to-empty.

## Fences: when what one send set in motion has been dispatched

An answer says what ONE participant decided. A host that injects a message on somebody's behalf
sometimes needs a different fact: that the work the message **set in motion** here has run — an
agent that typed a key and wants a picture of what the key did, when the key's consumer paints
only after several deliveries of its own. The answer to the injection cannot say that (the
owner answers before its consumers run), and a later request cannot be relied on to queue behind
it (a consumer's follow-ups are queued *as they happen*, so a request that arrives in the middle
of them is dispatched in the middle of them).

A **fence** is the bus's own record of it. A host opens one with the send:

```cpp
loom::Fence fence;
bus.send_as_fenced(session, input_holder, std::move(msg), &fence);   // or send_as_to_role_fenced
// ...turns...
bus.fence_state(fence);    // Open, then Settled -- never back
bus.release_fence(fence);  // Unknown from now on
```

It names the envelope that send queued and **every envelope queued from inside the dispatch of
anything it already names** — the handler's sends and publications, the refusals and
dispatch-refusal notices that dispatch produces — which is the synchronous dispatch ancestry
`BusEvent::dispatch_parent` records ([history](history.md)), and nothing wider. It reads `Open`
while any of those is queued or being dispatched and `Settled` once every one has been: its
handler returned or threw ([MSG-10](../laws/messaging-laws.md#msg-10--a-callback-that-throws-costs-the-delivery-not-the-bus)),
or the bus refused it.

**What `Settled` does not say.** Nothing about answers: a request delivered to a participant
that never answers is dispatched, and settles, and silence stays silence. Nothing about work a
participant deferred — a timer's later firing, a deferred answer spent from an unrelated later
delivery (an answer belongs to the fence of the delivery it is *spent* from), an out-of-process
child read on a later turn, another host. And nothing about the rest of the bus: unrelated work
is queued before, among and after the fence's envelopes and is never waited for, so a fence
settles on a bus that never empties. A fence whose ancestry never stops — a handler that always
re-sends to itself — stays `Open` for as long as it runs; there is no deadline in it.

**Host-held and bounded.** A weave holds no `Switchboard` and opens no fence; the verbs sit
beside `send_as` because a host speaking for somebody else is the one that asks. At
`Switchboard::kMaxFences` held, a fenced send queues **nothing** and returns an invalid ticket —
never an unfenced send in its place. The output handle pointer must be non-null; a null
pointer is refused before allocating a record or queuing work. A fenced send made from inside a delivery that is itself
fenced begins its own fence and is not counted in the enclosing one: the host is speaking for
somebody else, not continuing that delivery's work. Ids are never reused. The bridge's
`Settled` is this, across a socket ([bridge](bridge.md#what-a-session-is-told)).

**Where a delivery sits, read from inside it.** `Switchboard::current_dispatch()` is the
delivery being dispatched right now — its `seq`, its `dispatch_parent` and the fence it belongs
to (invalid when none) — and nothing while no handler runs. It is host wiring, like the fence
verbs: a relay reads it inside a listener's delivery to say which delivery published what it is
forwarding and which fence (so which opener's send) set it in motion
([observation](observation.md#cause-what-the-subscribers-own-send-set-in-motion)). The bridge
server's `settle_origin(fence)` says which session and correlation opened a fence it holds.
`Switchboard::participant(id)` is a participant's `(life, incarnation)` as the bus knows it now.

## Tests

Suites `switchboard` (the `fence:` cases among them), `provenance`, `capabilities`, `poke`,
`poke_tree`, `describe`; the bridge suite for the bridge protocol and the crossing's settlement.
