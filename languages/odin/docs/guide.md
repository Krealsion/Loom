# Writing a weave in Odin

## Summary

This guide is for an Odin programmer who wants to write a weave for
[Loom](https://github.com/Krealsion/Loom): one participant on Loom's bus, loaded from a shared
library, that receives messages, sends them, keeps a state, and is answered and refused exactly as
a C++ weave is. It covers every part of the `loom` package: how a type becomes a shape, how a
weave is declared and exported, everything a handler can say through its `Mail`, how a weave is
made with a value or provides a function, and where an Odin weave differs from a C++ one.

After it you can write a weave that does all a C++ weave does through Loom's C ABI, build it, and
load it beside C++ weaves that speak the same shapes.

### Glossary

- **Shape**: Loom's name for a schema: a name, a version and fields, identified by a content id.
- **The door**: Loom's C door, `loom::c`, the library through which the package builds, reads,
  serializes and admits every value.

## Types are shapes

A named struct is a record shape, a named union a union shape, and a named enum an enumeration.
Each is named by its type's name, at version 1, and its fields are the struct's in the order they
are declared. A C++ `ZEN_SHAPE` with the same name, version and fields is the same shape, with the
same content id, so the two languages agree on a message without sharing a line of code.

| Odin type | Loom kind |
|---|---|
| `i64`, `int` | Int |
| `f64` | Float |
| `string` | Text |
| `bool` | Bool |
| `[]u8`, `[dynamic]u8` | Bytes |
| `[]T`, `[dynamic]T` | a List of `T` |
| `Maybe(T)` | an optional field of `T`: absent when nil |
| a named struct, union or enum | that shape, nested |
| `any` | a value of any shape the weave knows |

Any other type has no Loom kind, and a shape that holds one is refused when the weave is made,
with words saying which field: an integer is `i64`, a float `f64`.

A union's cases are named by the shapes of its variants. A case that carries nothing is a variant
of a distinct `loom.Nothing`, named by its type:

```odin
Moved   :: struct { dx: f64 }
Stopped :: distinct loom.Nothing
Step    :: union { Moved, Stopped } // the C++ twin: std::variant<Moved, std::monostate>
```

An enum's members are its cases, named as they are spelled. A shape whose name is not an Odin
identifier, a version other than 1, or a union whose cases need names of their own is declared
from an `@(init)` procedure, before the shape is first used:

```odin
@(init)
shapes :: proc "contextless" () {
	loom.declare(Prepare_Station, "PrepareStation")
	loom.declare(Ledger, "Ledger", version = 2)
}
```

Loom's own shapes are declared in the package with Loom's names: `loom.Ask_Ended`,
`loom.Dispatch_Refused`, `loom.Ack`, `loom.Refused` and `loom.Result`. Each is checked, when it is
first made, against the definition the door holds, so an Odin type that drifted from Loom's is
refused rather than spoken.

## A weave

A weave is a state struct, one handler for each shape it accepts, and one exported procedure:

```odin
@(export)
zen_weave_abi :: proc "c" () -> ^loom.Weave_Abi {
	return loom.export_weave(Count, accepts = {loom.accept(Ping, on_ping)}, emits = {Pong})
}
```

A handler takes the state, the message and the delivery's `Mail`:
`proc(state: ^Count, ping: Ping, mail: ^loom.Mail)`. Before it runs, the message's bytes have been
admitted by Loom's gate, in the host and again in the weave's own image against its own shapes. A
message's strings and lists are made in the temp allocator and live for the delivery: clone what
the state keeps.

`emits` names what the weave says it emits. It grants nothing: the host decides what a weave may
say, and the declaration is checked against every other weave's definition of the same name when
the weave loads. One library holds one weave.

`export_weave` takes, besides: `provides`, the functions it provides; `made_with`, the value it is
made with; `init`, which makes the state of a weave made from nothing and may refuse; `release`,
which frees what the state holds when it is replaced or destroyed; `policy`, its lifecycle policy
(at most 4 reloads, revived from the last good state, unless it says otherwise); and `requests`,
what it asks of its host, which is advice the host decides alone.

### The state, and what the instance keeps apart from it

The state struct is a shape: the snapshot carries it, and a revival restores it, admitted through
the gate first. A field tagged `loom:"-"` is no part of the shape. The instance keeps it, no
snapshot carries it, and it survives a revival of the same instance: a deferred answer, a cache, a
handle.

```odin
Station :: struct {
	n:       i64,
	pending: loom.Deferred_Answer `loom:"-"`,
}
```

## What a handler says

Every verb builds its message as a value of its shape, serializes it through the door and hands it
to the host's door for it. The host stamps the sender, checks the grant and admits the bytes. A verb
whose door this host does not have refuses, and is never sent another way instead.

- `loom.reply(mail, msg)` sends to the delivery's reply address, or its sender, echoing the
  correlation. `loom.send(mail, target, msg)` sends to one weave, `loom.send_to_role(mail, role,
  msg)` to whoever holds a role, `loom.publish(mail, msg)` to everyone who accepts the shape.
- `loom.answer(mail, msg)` answers the message being handled, once, with Loom's word that it is the
  answer. `loom.defer_answer(mail)` takes that one right away for later, and
  `loom.answer_deferred(pending, mail, msg)` spends it from a later delivery;
  `loom.release_deferred` abandons it.
- `loom.ask(mail, target, msg)` and `loom.ask_role(mail, role, msg)` send and say they wait on an
  answer: Loom follows the ask to its answer or to one `loom.Ask_Ended`. A weave that asks accepts
  `loom.Ask_Ended`, or the ask is refused and queues nothing.
- `loom.as_role(mail, role)` speaks as a role the weave holds: `loom.send(loom.as_role(mail,
  "matchmaker"), player, msg)`. The host verifies the role when the statement is made.
- `loom.call(mail, role, argument, Out)` calls the function the holder of `role` provides, now,
  inside the handler: `(answer, refusal, words)`, the refusal `.None` exactly when there is an
  answer. The grant needs a call rule.

A send answers a `loom.Ticket`: `loom.ok(t)` when something was queued, else `t.refusal` says why
where the host said (`.Pending_Per_Sender`, `.Role_Authorship_Denied`, `.Ask_Ended_Not_Accepted`),
and `t.status` is the host door's own answer. A send the grant does not permit is queued and refused
at delivery, as Loom refuses it for any weave.

The delivery's facts are the host's, and no sender writes them: `mail.sender`, `mail.reply_to`,
`mail.correlation`; `loom.answers_ask`, `loom.ask_ended`, `loom.dispatch_refused` and
`loom.lifecycle_attested` (with `mail.attested_sequence`); `mail.authored_role` and
`loom.authored_from_role(mail, role)`, the role the message was deliberately spoken as;
`mail.addressed_role`, the role it was sent to; and `loom.turn_ms` and `loom.turn_date_ms`, the
turn's time, when the host's wait began the turn.

## Made with a value, and a function provided

A weave made with a value declares the value's shape and how its state is made from it; a
non-empty refusal refuses the making, and those words are the load's:

```odin
make_from :: proc(m: ^Made, setup: Setup) -> (refusal: string) {
	if setup.start < 0 {
		return "a start below zero"
	}
	m.count = setup.start
	return ""
}
// export_weave(Made, ..., made_with = loom.made_with(Setup, make_from))
```

A provided function is of its argument alone: it is handed nothing of an instance, and sends and
reads nothing. `loom.provide(add)` takes `proc(Add) -> Sum`, or `proc(Add) -> (Sum, string)` for a
function that can fail, in words.

## Building and loading

`cmake/loom-odin.cmake` builds an Odin weave against Loom's C door. A project of your own takes it
from the installed package, where `find_package(loom)` names this folder:

```cmake
find_package(loom REQUIRED)
include(${LOOM_LANGUAGES_DIR}/odin/cmake/loom-odin.cmake)   # sets LOOM_ODIN_FOUND
loom_odin_weave(responder path/to/responder)   # builds weaves/responder.so, or .dll
```

Your weave imports the package where it is: copy `loom/` beside it, or import it by its path.

Without CMake: `odin build <folder> -build-mode:dll` with the door's library on the linker's line,
`-extra-linker-flags:"-L<Loom prefix>/lib -Wl,-rpath,<Loom prefix>/lib"` on Linux and
`-extra-linker-flags:/LIBPATH:<folder of loom-c.lib>` on Windows, and on Windows `loom-c.dll`
beside the weave.

A host loads an Odin weave as it loads any other: through the kernel's control door, a boot plan
of the supplied `loom-host`, or a reload. The host reads its descriptor through the C ABI and
cannot tell it from a C++ weave's.

## Where an Odin weave differs from a C++ one

- **No poke doors.** A C++ weave on `WeaveBase` also accepts the five `zen.Poke*` doors, through
  which a console reads and writes its state's fields by name; an Odin weave answers the
  self-description door, `zen.DescribeAccepted`, and not those. Its manifest is the C++ twin's,
  less those five.
- **A panic ends the process.** A C++ weave's exception is caught at the seam and becomes a status.
  Odin has nothing to unwind, so the package never panics on what crosses the seam, forged bytes
  included, and a handler that panics ends its host as an abort in a C++ weave does.
- **Memory is the weave's.** A message lives for its delivery, in the temp allocator. A state's
  strings and lists are made with the heap when the state is revived or made with a value, and
  freed by the weave's own `release`, which knows which of them it allocated.
- **No Senses.** A weave of this package claims and reads no latest claim.

## Closing summary

An Odin weave is a state struct, a handler for each shape it accepts, and `export_weave`, built as
a shared library against Loom's C door. You can now declare shapes that match their C++ twins,
write handlers that reply, answer, defer, ask, call and speak as a role, make a weave with a value
or have it provide a function, keep instance data apart from its state, and build and load it. The
witnesses in `tests/` show each of these beside its C++ twin, when a line here needs an example.
