# Sense laws (SENSE)

Reference: [senses](../reference/senses.md). Guide:
[observing](../guides/observing.md).

A **Sense** is a deliberate immutable claim of the latest observation a
participant has made available. It is the second thing a participant can say:

```text
MESSAGES   what happened / what I want done      causal, FIFO, queued
SENSES     what I currently claim is so          acausal, latest-only, pulled
```

The canonical term is **latest claim**, used everywhere. Never "current state",
never "same-frame truth", never "latest real state".

## SENSE-01 — A claim is authored observation, not shared state

LAW — A Sense is a value a participant **deliberately claimed**, materialized by
Loom and handed to readers **by value**. No reader holds a pointer, reference or
alias into a claimant.

MEANS
- `other.sense.health = 9000;` has no spelling — a reading owns its copy, and
  scribbling on it reaches nobody;
- mutation of another participant remains what it always was: intentional Loom
  traffic (a domain message, a Poke, an authorized operation);
- a claim is admitted through the one gate before it is stored, so the
  repository never holds a value that did not pass the gate;
- a claim is an act: nothing is claimed on a weave's behalf, ever.

DOES NOT MEAN
- that reading is free of authority — see SENSE-05;
- that a Sense is a message: claiming and observing enqueue nothing, allocate no
  seq, and produce no `BusEvent`;
- that a weave may claim any shape — only what it declared (SENSE-04).

PROVEN BY — `Switchboard::claim_as` / `observe`, `SenseReading::value`
(`std::optional<Value>`, by value; the repository is private and reached only by
container operations); suite `sense` (the reading-owns-its-value case, the
no-bus-traffic case), suite `kernel` (dynamic parity: a loaded reader receives
bytes, never a host pointer).

## SENSE-02 — A claim becomes visible at the claim call, and predicts nothing

LAW — A successful claim is visible to any observation that happens after it.
Loom never applies queued work speculatively to make a claim look current.

MEANS
- a reader delivered **after** a state-changing message observes the new claim;
  one delivered **before** it observes the previous claim;
- the repository reorders nothing, because it never participates in causality at
  all;
- pending FIFO work may already make a claim stale with respect to what happens
  next, and Loom says so rather than hiding it;
- the settlement rule is the smallest one available: because dispatch is
  single-threaded and non-reentrant ([MSG-01](messaging-laws.md)), no other
  participant can run between a claim call and the end of the handler that made
  it, so "visible at the call" and "visible at handler completion" are
  indistinguishable to everyone except the claimant observing itself. Loom takes
  the simpler rule and has no settlement step to forget.

DOES NOT MEAN
- that a claim is the truth about the world — it is the latest claim Loom
  accepted from that author, and nothing more;
- that a handler's claims are transactional: there is no rollback, and a claim
  made mid-handler stands even if the handler later throws;
- that revisions are a clock — a revision orders replacement **of one key**, and
  is not comparable across keys.

PROVEN BY — `Switchboard::claim_as` (writes on the call); suite `sense` (the
ordering witness, the no-future-knowledge witness, the newer-claim-always-wins
case).

## SENSE-03 — Role movement never relabels a predecessor's claim

LAW — A role claim records the exact weave that made it. When the role moves,
the claim is still that weave's, stamped `role_holder_is_current == false`. A
successor is considered to have claimed nothing until it deliberately claims.

MEANS
- a role-bound reading after a replacement returns the predecessor's claim, with
  `author`, `role` and the staleness stamp all truthful;
- the alternative — returning nothing — is **deliberately rejected**: it would
  collapse "this role has never claimed" and "this role's claim is the
  previous holder's" into one empty answer, and those are different facts. A
  reader wanting the strict view writes
  `if (r && r.by.role_holder_is_current)`, which is one visible line;
- once the successor claims as the role, the role-bound view follows it, at
  the next revision of the same key;
- `author_life_is_current` answers the same question about the claiming *life*,
  mirroring `BusEvent::sender_life` / `sender_life_now`.

DOES NOT MEAN
- that a stale claim is withheld — staleness is a stamp, never an absence;
- that a sealed candidate can pre-claim a role: it does not hold the role, so
  it is refused (SENSE-04);
- that the reading is recomputed history — the author, life and incarnation are
  stored as of the claim; only the two "is that still true?" questions are asked
  at read time, so they can never go stale inside the repository.

PROVEN BY — `Switchboard::authorship_of` (currency asked at read, never stored);
suite `sense` (role movement, and the role/personal separation), suite
`kernel` (the same across a real committed admission, where the role moves in
place), suite `handoff` (the same across a full authored handoff).

## SENSE-04 — Claiming as a role is explicit; the claim-set is a contract

LAW — A weave may claim only shapes it declared in `Claims<...>`, and may claim
**as a role** only if it holds that role at the claim moment. Holding a role
attaches nothing.

MEANS
- the same holder's personal claim and role claim are different keys, and a
  reader can tell — this is [MSG-07](messaging-laws.md#msg-07--role-authorship-is-explicit)'s
  law in the Sense category, reusing the same `as_role(...)` grammar because it
  is the same law;
- an undeclared shape refuses `Undeclared`; an unheld role refuses
  `RoleNotHeld`, and **nothing is stored** — never a silent downgrade to a
  personal claim;
- the claim-set registers at mount, so a participant's Sense capability is
  discoverable **before** it has claimed anything, rather than after a runtime
  claim accidentally reveals a shape;
- `Claims<...>` is a third list because a claim is neither an accepted message
  nor an emitted one. Reusing `Emit<...>` was rejected: a Sense is not an emitted
  message, and a shape declared as sendable says nothing about what may be
  claimed. All three lists register at mount, by definition
  ([decision](../decisions/declared-vocabulary-is-agreed-at-admission.md)); what
  is particular to this one is that it is enforced at the claim doors.

DOES NOT MEAN
- that the claim-set widens anything — it is a declaration, not a grant;
- that a role holder's ordinary claim becomes the role's (the exact
  MSG-04/MSG-07 mistake in a new costume);
- that declaring a shape claims it: a declared, never-claimed Sense reads
  `NoClaim`;
- that **no mechanism** can attribute a claim to another weave. The law binds
  *participants*: `Mail` offers no spelling for it, so an ordinary weave claims
  as itself or as a role it holds, and a loaded artifact reaches only the
  gated path where the host verifies membership. The trusted root/host door
  `Switchboard::claim_as` / `role_claim_as` names the claimant explicitly, as
  `Switchboard::send` is the ungated send. Saying otherwise would overstate the
  law and leave a weaver auditing provenance unaware that a host-authored
  claim is representable at all.

PROVEN BY — `Switchboard::make_claim` (declaration check), `role_claim_as`
(`holds_role_now` at the claim moment); suite `sense` (personal and role
claims kept apart, the unheld role and the undeclared shape refused, the
discovery case), suite `kernel` (the sealed candidate refused, and dynamic
parity).

## SENSE-05 — Reading is authorized, and the repository is bounded

LAW — Observing a shape requires an explicit **observe rule** on the reader's
grant, absent by default. The repository retains one claim per meaningful current
key and nothing else.

MEANS
- no existing weave gained any reach from Senses existing, so a Sense repository
  is not a universal data-exfiltration rail: reading takes a deliberate host
  decision, out of band, exactly as sending does;
- a send rule is **never** consulted for a read. The two answer different
  questions ("may you emit this shape *there*" vs "may you pull it"), and
  reporting one as the other would send a weaver to edit the wrong thing;
- refusal, absence and staleness stay three different answers: `NotAuthorized`,
  `NoClaim`, and a stamped stale reading;
- a weave is handed a claim only in the definition it reads it in. A claim is
  admitted at its claimant's declaration and a reader's shape is declared nowhere,
  so the two can differ under one name and version; a claim of another definition
  is refused `OtherDefinition`, its authorship kept, rather than read as the
  reader's own. A loaded or boxed reader re-admits the claim's bytes against its
  own definition, to the same end;
- authorization happens **before** the lookup, so an unauthorized reader cannot
  learn whether a claim exists;
- keys: personal claims die with the weave; role claims die when the role
  becomes unheld. A replacement's admission overwrites the holder in place and
  never passes through unheld, which is exactly why a predecessor's role claim
  survives it (SENSE-03);
- a reload or a thousand re-claims replace the value under one key — the
  repository is bounded by registered weaves × declared shapes plus held roles ×
  shapes, never by claims ever made and never one entry per historical
  incarnation.

DOES NOT MEAN
- that reading is narrowable by claimant — the rule selects a **shape**,
  which is the granularity `allow_to_any` already has for sending. A
  per-claimant rule waits for a consumer that needs it;
- that the host is gated: holding a `Switchboard&` is root authority, and its
  `observe` is ungated exactly as its `send` is;
- that the host's `observe` by name and version compares definitions: it returns
  the claim as claimed, and a host reading it as a shape of its own compares the
  two first (`same_identity`), as the host's wait does;
- that a dropped claim is a claim that was wrong — a role with no
  role holder simply has no current claimant, and keeping the claim would be a
  claim by nobody.

PROVEN BY — `Grant::permits_observe` (its own rule vector),
`Switchboard::observe_as` (authorization before lookup),
`forget_personal_claims` / `forget_role_claims`, the weave's door
(`WeaveBus::in_readers_shape`); suite `sense` (the bounded repository and its lifetime witness,
the authorization witnesses, a claim of another definition), suite `kernel` (a loaded reader
refused without a rule; `Kernel::load`'s explicit-grant overload; a native reader of a loaded
claimant's claim in another definition, and its boxed twin in suite `box`), suite `host_reactor`
(the wait's own read).

## SENSE-06 — A publication is shown, and what the showing came to is recorded, never assumed

LAW — When a joint operation publishes a value under a claimant's key, the
claimant is **shown** it once, before its next delivery and before its next
snapshot. What the showing came to — Applied, Declined, Failed, or Lost when the
claimant was removed unshown — is recorded against exactly that participant and
publication. Publication is not application; nothing is read as Applied except
the defined Applied answer.

MEANS
- no reader — a delivery, a poke, a snapshot, an observer — can find a weave
  standing behind a claim it has not been shown;
- **Declined is an answer, not a failure**: a functioning owner that keeps or
  reconciles state of its own is not held; its next ordinary claim replaces the
  published value; a reload re-shows nothing; the initiator is told, naming it.
  A successor shown what its predecessor prepared answers this, and a repaired
  owner is therefore never proof that its old operation applied;
- **Failed holds the claimant**: every delivery to it (a Poke included) is
  refused `ApplicationFailed` by exact attempt, its ordinary snapshot is
  refused, and the hook is never re-run for that incarnation. A reload shows
  the successor again; removal ends the hold and reads Lost for an unshown part;
- a native throw is recorded Failed **before** it is re-raised to the host
  (MSG-10's discipline); `PublishedClaim::Failed` records the same without an
  exception; across the ABI the slot's status is the fact, mapped exactly as
  `zen/kernel/abi.h` says, and a hook return type the SDK cannot read is refused
  at compile time;
- a substrate door that mutated the weave's state (a performed `zen.PokeWrite`
  or `zen.PokeResetState`) runs the participant's `after_delivery`, so its
  claim follows its state whichever door moved it; the doors that only read or
  refuse invalidate nothing.

DOES NOT MEAN
- that the bus retries, rolls back or times out an application — repair is the
  owner's (a reload or a removal), and observation never retries a hook;
- that a warning followed by an ordinary `void` return is anything but Applied —
  expected non-application is said as `Declined` or it was not said;
- that the initiator's notice is the fact — the record is (SENSE-07);
- that the host is relieved of a native exception: recorded, then re-raised,
  and the host loop decides what a held owner's throw costs.

PROVEN BY — `Switchboard::observe_published_claims` (the showing driver:
fixed order, stops at the first failure), `note_application`,
`ClaimRecord::application` / `published_by` / `published_revision`,
`RefusalReason::ApplicationFailed`, `SnapshotAccess`,
`reset_failed_application_for_successor`, `WeaveBase::published_as` (the
three return types, `static_assert` on any other), `HostAdapter::claim_published`
(`src/kernel/kernel.cpp`, the status mapping); suite `joint` (the showing before
the next handler and snapshot, the loaded claimant, the loaded and native
failures held and repaired, several publications under one weave, Lost, the
mutation doors, Declined native and loaded), the `hook_return_types` entry.

## SENSE-07 — An operation's record is kept until its initiator releases it

LAW — A joint operation's record — Committed with its application, or Aborted
with its reason — is kept until its initiator explicitly releases it or the
initiator's own life or incarnation ends, within `kMaxJointOperations` records
live or unreleased per bus. Only a released slot is reused; a released record
reads Missing.

MEANS
- publication is not the end of an outcome's lifetime, and a queued
  notification is not consumption: the initiator's `zen.JointApplied` /
  `zen.JointEnded` is a promise the record will still be there when it re-reads;
- an unrelated `begin` — any initiator's, any keys — takes nothing from a record
  somebody is still owed; genuine exhaustion is refused `Exhausted`, in words;
- releasing a committed record early relinquishes its later notices (a repair's
  re-settlement is told to nobody) and nothing else: the claimants' application
  facts and a failure hold live on the claim records, untouched;
- an initiator's replacement, removal, death or revival retires every record it
  began; a successor at the same address inherits none, as it inherits no
  authority — the `JointAuthority` names the exact life and incarnation it was
  minted for, is refused `NotInitiator` once either moves, and the host mints
  again for the successor (retiring the records and refusing the retained
  capability are two obligations); a stale notice meets a record that says
  Missing and decides nothing; a duplicate release is `NoSuchOperation`;
- a valid authority reaches only the records its holder began: a verb named
  with another initiator's operation id is refused `NotInitiator` before the
  record is touched, and nothing of that record — state, offers, notices owed —
  changes; a refusal is judged by what it changed, never by its name alone.

DOES NOT MEAN
- that Loom keeps a history — `kMaxJointOperations` records is a bound, not a journal, and no
  fairness between initiators is promised: what one keeps, all pay for;
- that a Preparing record can be released — it is live; cancel it;
- that a record's release repairs or unholds anything — those are the
  claimants' facts, never the operation's slot.

PROVEN BY — `Switchboard::begin_joint_as` (only a Missing slot is taken),
`release_joint_as`, `retire_joint`, `invalidate_joint_for` (the initiator's
lifecycle), `joint_records`, `kMaxJointOperations`; `mint_joint_authority` and
`joint_authority_check` (the exact life and incarnation), `commit_joint_as`
(ownership before any effect); suite `joint` (bounds and retention until
release, the committed record outliving an unrelated begin under both
schedules, the aborted record outliving one, the initiator's lifetime, the
foreign initiator, the retained capability).

## SENSE-08 — A derived claim is made at each read, and is never behind what it is made of

LAW — A derived claim's value is made by Loom at each read, from the bus's live
tables, by the derivation its claim named; no value is stored, so no read
returns what was so only before a change.

MEANS
- a read after a role moves, a weave is replaced or a participant ends shows
  it, with no claim made since, as the control door's answers do
  ([KERN-03](kernel-laws.md#kern-03--role-truth-is-derived-never-cached)); a
  read inside the handler that made the change meets what the change left;
- the claim is still an act, checked as one: made through the host's door
  `DerivedClaims::derive_role_claim_as`, only by the role's holder at that moment and only of
  a shape in its `Claims<...>`, or refused and nothing stored (SENSE-04);
- it is keyed, read and ended as a role claim: a reader needs its observe rule
  (SENSE-05), the role's end drops it, a move in place leaves it stamped
  (SENSE-03), and the claimant's next ordinary claim of the shape replaces it;
- the derivation is a function of the bus alone, `Value (*)(const
  Switchboard&)`, which captures nothing and changes nothing, so the value has
  no source but the tables;
- its revision counts its claims, and says nothing about the tables' changes.

DOES NOT MEAN
- that a weave can derive a claim: `Mail` has no spelling for it, and a loaded
  artifact reaches only the gated claim doors;
- that a reading is a table a reader may keep: the next read is made again,
  and a copy a reader keeps is its own, and falls behind;
- that a derived value is authority: Loom's participants claim names what each
  participant declared, never what it may send;
- that another weave can make a claim a reader takes for Loom's participants
  claim: its role, `kParticipantsRole`, is Loom's own, bound only by
  `DerivedClaims::mount_claimant`, the door `mount_participants` mounts its
  claimant through, and held by that claimant or by nobody
  ([MSG-13](messaging-laws.md#msg-13--a-weave-answers-to-the-set-of-roles-it-was-bound-to)).

PROVEN BY — `DerivedClaims::derive_role_claim_as`, `Switchboard::observe_role`
(the value made at the read), `loom::host::participants_now`; suite `sense`
(the derived claim made at each read, refused and stored nothing, replaced and
ended), suite `participants` (a role moved, a weave replaced in place, a
participant ended, a read inside the handler that changed the table), suite
`kernel` (a loaded holder, a reload in place, a loaded reader).
