# Senses — reference

The second thing a participant can say. Laws:
[SENSE-01..05](../laws/sense-laws.md).

```text
MESSAGES   what happened / what I want done      causal, FIFO, queued
SENSES     what I currently claim is so          acausal, latest-only, pulled
```

A **Sense** is *a deliberate immutable claim of the latest observation a
participant has made available*. The canonical term is **latest claim** — never
"current state", never "same-frame truth".

## Why it is not a message

A renderer, inspector, status panel or editor warning asks for already-known
state many times. Expressed as traffic that is
`ask → FIFO → handler → answer → FIFO → reader`: six steps, two queue turns, and
no causality added. A Sense is a synchronous read of a value somebody already
decided to expose.

It is deliberately **not** a second state system: it carries no causality,
participates in none, reorders nothing, never applies queued work speculatively,
and never grows a journal.

## Claiming

```cpp
class Lamp : public loom::WeaveBase<Lamp, LampState,
                                    loom::Accept<Dim>,
                                    loom::Emit<>,
                                    loom::Claims<Brightness>> {
    void on(const Dim& d, loom::Mail& mail) {
        state_.level -= d.by;
        mail.claim(Brightness{state_.level});             // personal
        mail.as_role("room.light").claim(Brightness{...}); // as the role
    }
};
```

`Claims<T...>` is a third declaration list beside `Accept<...>` and `Emit<...>`,
because a claim is neither a delivered message nor an emitted one. Like the
other two lists it **registers** at mount, by definition and with every shape it
nests — which is what makes a participant's Sense capability discoverable before
it has claimed anything, and what makes two participants that spell one Sense
differently disagree at the door
([decision](../decisions/declared-vocabulary-is-agreed-at-admission.md)). Unlike
`Emit<...>` it is also **enforced**: an undeclared shape refuses at the claim
doors, where `Emit<...>` gates no send.

`SenseClaimResult{accepted, why, revision}` is the verdict. `why` is one of
`Undeclared`, `RoleNotHeld`, `GateRefused`.

## Observing

```cpp
loom::SenseReading r = mail.latest<Brightness>(lamp_id);          // personal
loom::SenseReading r = mail.latest_from_role<Brightness>("room.light");
if (r) { Brightness b = loom::from_value<Brightness>(*r.value); }
```

The reading owns its value — `std::optional<Value>`, by value. There is no
pointer or reference into the claimant anywhere in the type, so
`other.sense.level = 9000;` has no spelling ([SENSE-01](../laws/sense-laws.md)).

`SenseRefusal` keeps each problem apart, because each sends you to a different
place:

```text
NoClaim         nothing has been claimed under this key
NotAuthorized   the reader's grant does not permit observing this shape
Undeclared      (claim side) the shape is not in Claims<...>
RoleNotHeld   (claim side) the claimant does not hold that role
GateRefused     (claim side) the value did not pass the gate
OtherDefinition the claim is of another definition of this name and version
```

**A reading is in the reader's own definition**, which is what makes
`from_value` above safe: that conversion assumes a value the gate admitted at
the reader's shape. A claim is admitted at its claimant's declaration, and the
shape a reader passes is declared nowhere, so under one name and version the two
can differ — a reader built against another header, or a claimant that
registered its own definition first. The weave's door compares them
(`same_identity`) and refuses a claim of the other definition `OtherDefinition`,
keeping `by`, so the reader can say whose claim it could not read; a loaded or
boxed reader re-admits the claim's bytes against its own definition instead
([SENSE-05](../laws/sense-laws.md)). The host's own `observe` by name and
version is ungated and returns the claim as claimed: a host reading it as a
shape of its own compares the two first.

## When a claim becomes visible

**At the successful claim call.** Nothing defers to handler completion; there is
no settlement step.

That rule is the smallest one available *and* indistinguishable from the
alternative: dispatch is single-threaded and non-reentrant
([MSG-01](../laws/messaging-laws.md)), so no other participant can run between a
claim call and the end of the handler that made it. Only the claimant, observing
itself, can tell them apart.

The consequence is the ordering guarantee, and it comes free from FIFO rather
than from anything this repository does:

```text
queue:  Damage{18}   ReaderTick   Damage{30}   ReaderTick
              ↓           ↓            ↓            ↓
         claim 82    reads 82     claim 52     reads 52
```

A reader queued **ahead** of a change reads the previous claim. Loom will not
apply queued work speculatively to make a claim look current
([SENSE-02](../laws/sense-laws.md)).

## Provenance

Every reading carries `SenseAuthorship`:

```text
author                         the exact weave that claimed
author_life                    + author_incarnation, as of the claim
author_life_is_current         is that still the life at that address?
author_incarnation_is_current  is that still the CODE at that address?
role                         the role it was authored as; empty = personal
role_holder_is_current       meaningful only when role is non-empty
revision                       monotonic per key; orders replacement of THIS claim
schema_name + version
```

`author_life_is_current` mirrors `BusEvent::sender_life` / `sender_life_now` —
the same question, the same answer shape. All three "is that still true?" fields
are asked **at read time and never stored**, so they cannot go stale inside the
repository.

**The two generation facts are independent, and that is the point.** A live
replacement swaps the code behind an id without ending its life, so afterwards a
predecessor's claim reads `author_life_is_current = true` and
`author_incarnation_is_current = false`. The claim is not rewritten and not
withdrawn — it still says which incarnation made it — but a reader can now tell a
predecessor's still-valid historical claim from one the *current* incarnation
authored. A real death-and-revival moves both, so neither field is a slower copy
of the other.

A Sense value is therefore never naked globally-trusted data: a reader can always
answer *who claimed this?*

## Personal is not role

Holding a role attaches nothing. The same holder's `mail.claim(x)` and
`mail.as_role(R).claim(x)` land under **different keys** — separate maps, so a
personal claim is not reachable through a role key and cannot be promoted into
one. This is [MSG-07](../laws/messaging-laws.md#msg-07--role-authorship-is-explicit)'s
law in this category, in the same grammar, because it is the same law.

## Role movement

After a replacement moves the role, a role-bound reading still returns the
**predecessor's** claim, stamped `author = predecessor`,
`role_holder_is_current = false`. It is never relabelled, and the successor is
considered to have claimed nothing until it deliberately claims.

Returning nothing is deliberately rejected: it would collapse "this role has
never claimed" and "this role's claim is the previous holder's" into one empty
answer. The strict reading is one visible line:

```cpp
if (r && r.by.role_holder_is_current) { ... }
```

## Authority

Reading requires an **observe rule**, absent by default:

```cpp
Grant{}.allow_observe("Brightness", 1)   // this shape
Grant{}.allow_observe_any()              // an inspector, a renderer, a console
```

A **send rule is never consulted for a read**. They answer different questions
("may you emit this shape *there*" vs "may you pull it"), and reporting one as
the other sends a weaver to edit the wrong thing. Because the floor is empty,
no weave gains reach from Senses existing — a Sense repository is not a universal
exfiltration rail. Authorization happens *before* the lookup, so an
unauthorized reader cannot learn whether a claim exists.

A loaded artifact's observe rules come from its grant, and every source of one is the host's:
the grant its `AdmissionPolicy` answers at `AdmissionStage::Speak`, its baseline for good
([admitting a loaded artifact](capabilities.md#admitting-a-loaded-artifact)); the grant
`Kernel::load`'s explicit-grant overload names at the call site; and a rule a holder of a
host-minted `GrantAuthority` delegates to it live ([live delegation](capabilities.md#live-delegation)).
Reading another participant's claims is a host decision, not a consequence of being loadable.

**The substrate's own mutation doors are mutations.** A weave that derives its
claim from its state re-claims in `after_delivery(Mail&)`, which `WeaveBase`
runs after every handler — and after a substrate door that *changed* the state:
a performed `zen.PokeWrite` or `zen.PokeResetState`. A describe, a read, a
refused write or a bad literal changes nothing and runs nothing. Any hook that
runs "at the end of every delivery" is accounted against the doors the
construction layer answers before the weave's own dispatch (`zen/weave/poke.hpp`), and
this is which of them it covers ([SENSE-06](../laws/sense-laws.md)).

### Who can author a claim as someone else

Two different answers, and conflating them is the mistake:

| | can author a claim attributed to another weave? |
|---|---|
| an ordinary participant (`Mail::claim` / `as_role(R).claim`) | **no.** It claims as itself, or as a role it holds at that moment; there is no spelling for anything else |
| trusted root / host (`Switchboard::claim_as` / `role_claim_as`) | **yes, explicitly.** It names the claimant |

`Switchboard::claim_as(claimant, value)` is the host/root door, exactly as
`Switchboard::send` is the ungated send — the substrate's owner can attribute a
claim, because it is the thing that decides who exists at all. This does not
weaken the ordinary-weave law: `Mail` never exposes it, so an ordinary
participant cannot reach it, and a *loaded* artifact reaches only the gated path
where the host verifies membership itself and the library attests nothing.

It is documented rather than hidden because the distinction is diagnostic and
security-relevant: "no participant can forge an author" is true and useful; "no
mechanism exists" would be false, and a reader auditing provenance needs to know
that a host-authored claim is representable.

## A claim Loom derives at each read

A claim can be **derived**: its claimant names, through the host's door
`DerivedClaims::derive_role_claim_as(bus, claimant, role, shape, version,
derive)`
([`zen/switchboard/derived_claims.hpp`](../../include/zen/switchboard/derived_claims.hpp)),
a derivation, and Loom makes the value at each read by calling it on the bus,
rather than storing one
([SENSE-08](../laws/sense-laws.md#sense-08--a-derived-claim-is-made-at-each-read-and-is-never-behind-what-it-is-made-of)).
For a fact the bus itself holds -- who holds a role, which incarnation stands
behind an id -- a stored claim would be a second copy of the table, kept level
by re-claiming after every change that could move it, and a change nobody
re-claimed after would be read as stale truth. A derived claim has no copy to
fall behind: a read after a change is made from the bus that change left.

The derivation is `Value (*)(const Switchboard&)`: a function of the bus alone,
which can capture nothing and change nothing. Everything else is a role
claim's: the claimant holds the role and declared the shape in `Claims<...>`,
or it is refused and nothing is stored; a reader needs its observe rule; the
role's end drops it, and a move in place leaves it stamped
`role_holder_is_current == false`; the claimant's next ordinary claim of the
shape replaces it. Its revision counts its claims, never the bus's changes. A
weave cannot derive: `Mail` has no spelling for it, and a loaded artifact
reaches only the gated claim doors. A reading's made value that is not of the
declared shape is refused `GateRefused`.

Loom's participants claim is one: who is on the bus, the roles each holds,
whether it is alive, at which life and incarnation, and what it accepts and
declares it emits, read by a weave granted it inside its handler
([reading who is on the bus](capabilities.md#reading-who-is-on-the-bus)).

## Lifetime

| Key | Replaced by | Erased when |
|---|---|---|
| personal `(WeaveId, shape)` | a newer claim from that weave | the weave is unregistered |
| role `(role, shape)` | a newer claim as that role | the role becomes unheld |

Bounded by `registered weaves × declared shapes` + `held roles × shapes` — never
by claims ever made, never one entry per historical incarnation. A reload, a
revival or a thousand re-claims replace the value under one key.

An admission overwrites the role holder **in place** and never passes through
unheld, which is exactly why a predecessor's role claim survives a replacement
rather than being deleted.

**Joint publication.** Several claimants can change their latest claims
together, in one protected exchange, and each is then shown what was published
under its key — publication and application recorded as separate facts, and the
operation's record kept until its initiator releases it. Its own page:
[joint publication](joint-publication.md) ([SENSE-06, SENSE-07](../laws/sense-laws.md)).

## Native/dynamic parity

Senses cross the seam at [ABI v6](dynamic-abi.md): claim/observe doors both ways,
and the declared claim-set in the manifest. A loaded reader receives **bytes**
and re-admits them against its own definition of the shape, so no host pointer
into the repository ever reaches a library. The out-of-process pipe fails closed
in both directions, as it does for every door that needs a verified identity.

## Tests

Suite `sense` (ordering, authorship and its two generation facts, role movement,
personal and role keys, the bounded repository, authorization, discovery, the
reading-owns-its-value case, the no-bus-traffic case, a derived claim made at
each read); suite `kernel` (role claim across a real committed admission, the
sealed candidate refused, dynamic parity, and Loom's participants claim over a
loaded holder, a reload in place, a loaded reader and a load naming its role
refused); suite `handoff` (Senses meeting an authored handoff); suite `joint`
(joint publication, native and loaded); suite `participants` (Loom's participants claim, derived at each read:
a role moved, a weave replaced, a participant ended, a native holder, a weave
holding no role, a hand-built weave, a reader without the grant, another weave's
same-named claim, the bound, its role refused to a registration and never moved
off its claimant).
