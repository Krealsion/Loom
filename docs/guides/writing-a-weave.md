# Writing a weave

One task: a participant that hears one shape, keeps state, and speaks another.
The whole program below compiles — it is
[`examples/heartbeat_woven.cpp`](../../examples/heartbeat_woven.cpp), built in
the normal lane.

## Shapes are structs

```cpp
#include <zen/weave.hpp>
#include <zen/switchboard.hpp>

struct Ping {
    std::int64_t seq;
    ZEN_SHAPE(Ping, 1, ZEN_FIELD(seq));   // name, version, fields — the schema is derived
};
struct Pong {
    std::int64_t seq;
    ZEN_SHAPE(Pong, 1, ZEN_FIELD(seq));
};
struct Count {
    std::int64_t handled;
    ZEN_SHAPE(Count, 1, ZEN_FIELD(handled));
};
```

A published `(name, version)` is frozen forever — to evolve a shape you
publish a new version ([GATE-04](../laws/admission-laws.md)).

Every member is a required field, except a `std::optional<T>` member, which is
an optional field of `T`'s type: `std::nullopt` sends it absent, and an absent
field arrives as `std::nullopt`, never as a default. This one is not part of the
program above:

```cpp
struct Greeting {
    std::string to;
    std::optional<std::string> note;   // optional: std::nullopt is the field absent
    ZEN_SHAPE(Greeting, 1, ZEN_FIELD(to), ZEN_FIELD(note));
};
```

A shape with many members lists them in one `ZEN_FIELDS`, which makes the same
entries a `ZEN_FIELD` for each would: `ZEN_SHAPE(Greeting, 1, ZEN_FIELDS(to, note));`.

A list's element is never optional, and an optional field does not let one
version's values through another's gate
([required and optional fields](../reference/values-and-admission.md#required-and-optional-fields)).

## A weave is a class with typed doors

```cpp
class Responder : public loom::WeaveBase<Responder, Count,
                                         loom::Accept<Ping>, loom::Emit<Pong>> {
public:
    void on(const Ping& p, loom::Mail& mail) {
        ++state_.handled;               // Count is your state; snapshot/revive derive
        mail.reply(Pong{p.seq});        // speak — back to whoever asked, as yourself
    }
};
```

`Accept<...>` is what you hear (your accept-set — anything else refuses before
it reaches you). `Emit<...>` is what you declare you say. `state_` is your
declared state struct; the bus can snapshot, kill and revive you from it
without another line of your code.

**You get five doors you did not write**, and you cannot intercept any of them —
which is what makes the answers worth trusting. Four are the `zen.Poke*` doors
(inspect and manipulate your state's fields, under `ZEN_EXPOSE` / `ZEN_HIDE`);
the fifth is `zen.DescribeAccepted`, which answers *"what shapes do you
accept?"* from the very accept-set above. So your `Accept<...>` list is a
published fact, not just a filter: anyone the host authorizes to ask can read
it, reconstruct those shapes and build a form from them. That is a reason to
name your doors deliberately — and not a reason to hide anything, since knowing
a shape is accepted grants nobody permission to send it. See
[self-description](../reference/messaging.md#self-description--what-may-be-said-to-this-weave).

## Mount it

```cpp
loom::Switchboard bus;                       // the host owns this
loom::WeaveId responder = loom::mount<Responder>(bus);
bus.send(responder, loom::Message(loom::to_value(Ping{7})));
bus.drain_until_idle();                      // nothing runs until the host asks
```

`mount<>` registers the weave with a default grant matched to its `Emit`
declarations, plus the substrate's own answers (`allow_poke_answers`,
`allow_describe_answers` — the construction layer answers those doors, and its
answers are gated sends like any other). A host that wants tighter reach passes
its own `Grant` (`mount_granted`), and then decides for itself whether those
answers may leave. Speak only through the `Mail` you are handed — it stamps your
identity and authorizes every send against your grant.

A weave that needs something before its first turn is made with it: declare
`ZEN_MADE_WITH(Setup);` and a constructor taking `const Setup&`, and the host's load names the
value, admitted by the gate against `Setup` before the weave is made. In process,
`loom::mount_made<Responder>(bus, loom::to_value(Setup{...}), why)` makes it through the same
gate. It is data, never a door ([the creation value](../reference/dynamic-abi.md#the-creation-value)).

`mail.reply` sends to the reply address the incoming message carried, or else to its sender.
This `Ping` comes from the host with neither, so the `Pong` is refused `NoSuchTarget`; give the
host's send a reply address (`loom::Message(value, {}, listener)`) and it reaches `listener`.

## What happens, and the common failures

Delivery runs your `on(...)` only after the message passed authorization and
the gate. When something doesn't arrive, the refusal is a named, observable
event — the usual first three:

- `NotAccepted` — the target never declared that shape. Add it to `Accept`.
- `CapabilityDenied` — *your* grant doesn't permit that shape to that target.
  The host decides grants; ask for reach, don't grab it.
- `GateRefused` — the shape didn't conform (which field, expected/actual are
  in the refusal).

See [diagnostics](diagnostics.md) for reading the tap and the journal.

**A copied weave that kept a shape's name is refused at mount, not at delivery.**
A `(name, version)` publishes once per Registry — a kernel host's bus has one, and
it holds one definition of every shape every live participant has declared — and
every shape a weave declares — its `Accept` doors, its `Emit` list, its `Claims`,
and its state struct — together with every shape those nest, is registered when
the weave is mounted. So copy `Responder` to make a second participant, rename the
class and rename its doors, give the copy's `Count` a field of its own, and leave
`ZEN_SHAPE(Count, 1, ...)` spelled as it was: mounting it throws
`loom::SchemaConflict`, saying

```text
schema 'Count' v1 is already published with a different shape (published schemas are immutable)
```

and a host that loaded the copy from a library rather than compiling it in reports
that same sentence back to you, prefixed `load refused: `. The same holds for a
`Pong` you only emit and for a `Pos` that only ever sits inside some other shape —
the name is the promise, wherever you made it. Rename the shape too and both
mount. The condition is exact and worth knowing: two weaves that register the
*identical* shape share one published entry and neither is refused — that is the
rule working, not a loophole; and a published definition is held only while a
weave that declared it lives, so once the last one leaves, a different definition
may publish under that name
([LIFE-08](../laws/lifecycle-laws.md#life-08--a-schema-is-retained-by-a-live-claim-never-by-having-been-registered)).
What is refused is divergence under a name that was kept, because the name is
already a promise about somebody else's fields
([GATE-04](../laws/admission-laws.md)).

**If your handler throws**, the exception travels out to whoever asked for the
dispatch turn — it is the host's to catch, and Loom neither hides it nor punishes you for it.
Loom puts its own bookkeeping back before it leaves, so the bus keeps working and
the messages queued behind yours are still delivered; what you lose is that one
delivery, and the ambient right to answer it
([MSG-10](../laws/messaging-laws.md#msg-10--a-callback-that-throws-costs-the-delivery-not-the-bus)).
A `DeferredAnswer` you had already taken is yours to keep and still spendable.

## Call a function another weave provides

From inside your handler you can call a function another weave provides, and
have the answer or a refusal before the handler goes on. This is not part of
the program above. The function is named by its argument's shape, and it is
handed that argument and nothing else.

```cpp
struct Add {
    std::int64_t a;
    std::int64_t b;
    ZEN_SHAPE(Add, 1, ZEN_FIELD(a), ZEN_FIELD(b));
};
struct Sum {
    std::int64_t value;
    ZEN_SHAPE(Sum, 1, ZEN_FIELD(value));
};
// State is a declared state struct. provide is static and is handed nothing of it.
struct State {
    std::int64_t n;
    ZEN_SHAPE(State, 1, ZEN_FIELD(n));
};

// Provides is last, so Claims<> is written to reach it.
class Arith : public loom::WeaveBase<Arith, State, loom::Accept<>, loom::Emit<>, loom::Claims<>,
                                     loom::Provides<Add>> {
public:
    static Sum provide(const Add& add) { return Sum{add.a + add.b}; }
};

// The caller, from a handler. Work is the shape it accepts; it carries a and b.
void on(const Work& w, loom::Mail& mail) {
    loom::Called<Sum> r = mail.call<Sum>("arith", Add{w.a, w.b});
    if (r) {
        // r->value is the Sum
    } else {
        // loom::name_of(r.refusal()) and r.words() say why
    }
}
```

`arith` is the role the host bound `Arith` to. `mount<>` binds no role, and the
grant it builds carries no call rule. The caller's grant has to hold
`Grant::allow_call("arith", "Add", 1)`; pass that grant to `mount_granted`.
The rest is the reference
([calls](../reference/messaging.md#calls-a-function-of-its-argument-alone))
and [MSG-14](../laws/messaging-laws.md#msg-14--a-call-is-a-function-of-its-argument-alone).

## Deeper

[Messaging](messaging.md) (answers, roles, publish) ·
[dynamic weaves](dynamic-weaves.md) (the same class, loaded from a library) ·
reference: [messaging](../reference/messaging.md),
[values-and-admission](../reference/values-and-admission.md).
