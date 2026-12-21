# The C door: Loom's core from C and from any language that calls C

## Summary

The C door is a library, `loom::c`, through which a program written in C, or in any language
that can call C (Odin, Rust, Zig and others), reaches Loom's core: it makes schemas and finds
them by name and version, builds values and reads them, serializes them, parses bytes into a
claim that has no accessors, and admits that claim through Loom's one gate. It also writes the
descriptions a loaded weave hands its host: the manifest, the shape it is made with, and its
answer to the self-description door. With it, a weave in another language does through the C
ABI everything `ZEN_EXPORT_WEAVE` does for a C++ one, using Loom's own code for every value.

After this page you can link the door, build and read a value through it, admit bytes and read
the refusal, write a weave's manifest, and say what a binding in another language owes the
door and what it is owed.

### Glossary

- **The door**: the C library this page describes, `zen/c/loom.h` and `loom::c`.
- **A binding**: the layer another language writes over the door, as the Odin package in
  [`languages/odin/`](../../languages/odin/README.md) is.

## What the door is, and what it is not

The door is the core behind C function names. A schema it makes is a `loom::Schema` made by
the same builder `ZEN_SHAPE` uses, so it has the content id its C++ definition has; a value it
serializes has the bytes `loom::serialize` writes; a claim it admits passes or fails the same
`loom::admit`. It holds no wire format, no schema identity and no gate of its own, and a binding
that uses it holds none either ([DOOR-03](../laws/door-laws.md)).

It is not a host. It loads no weave, holds no bus and grants nothing: a binding writes a
weave's library, and the host that loads it is still Loom's kernel, reading the weave through
[the dynamic ABI](dynamic-abi.md) as it reads a C++ weave. It has no Senses: nothing in it
claims or reads a latest claim.

## Linking the door

The door is a shared library of its own: `loom-c.so` on Linux, `loom-c.dll` on Windows. Its copy
of the core is inside it, and on Windows its C++ runtime too, so a program in another language
links it as it links any C library and brings no C++ of its own. It exports its `loom_*`
functions and nothing else (DOOR-01).

From CMake it is one target of the installed package:

```cmake
find_package(loom REQUIRED)
target_link_libraries(my-program PRIVATE loom::c)
```

A build without CMake links the library and adds the package's `include/` to its header path:
`-lloom-c` on Linux, with the library's folder in its run path; on Windows the import library
beside the DLL. A MinGW-w64 Loom also installs the door's module definition, `lib/loom-c.def`,
from which a linker of the MSVC ABI makes the import library it reads (`lld-link /lib
/def:loom-c.def /out:loom-c.lib /machine:x64`). On Windows the DLL goes beside the weave that
links it, since Loom's loader looks there for what a weave needs
([opening a weave on Windows](kernel.md#opening-a-weave-on-windows)).

## Handles, ownership and text

Every object crosses as an opaque handle: `LoomSchema`, `LoomValue`, `LoomList`,
`LoomUnverified` and `LoomRegistry`. The type says who owns it. A non-const handle is the
caller's, released with its `_free`, or given to a function that says it takes it, as
`loom_value_set_value` takes the nested value. A const handle is borrowed from the handle it was
read from and lives, unchanged, while that one does: a value's shape, a nested value, a list.

Text crosses as a pointer and a length, UTF-8 with no terminator needed, and text read out is
borrowed the same way. Bytes the door writes, a serialized value or the words of a refusal, go to
a `ZenByteSink`, the same door-and-context pair the dynamic ABI writes through, which the caller
copies from at once.

## Making a schema

A schema is made from its form (record or union), its name and version, and its fields in order,
each a `LoomFieldSpec`. A field's type is a short list of `LoomTypeToken`s in the order a manifest
writes a type: a scalar or an open field is one token, a nested shape is one token naming it, and
a list is one `LOOM_LIST` token followed by its element's tokens. A list of lists of integers is
three tokens: `LOOM_LIST`, `LOOM_LIST`, `LOOM_INT`.

```c
LoomTypeToken int_t = {LOOM_INT, NULL};
LoomFieldSpec seq = {"seq", 3, &int_t, 1, /*required*/ 1, /*carries*/ 1};
LoomSchema* ping = NULL;
LoomStatus st = loom_schema_make(LOOM_FORM_RECORD, "Ping", 4, 1, &seq, 1, &ping, no_words);
/* loom_schema_content_id(ping) is the content id of `struct Ping { int64_t seq; ZEN_SHAPE(...) }` */
```

A union's case that carries nothing is a spec with `carries` 0, an enumeration's member. A shape
the core will not make, two fields of one name, a token naming a record as a union, a union with
no case, is `LOOM_ERR_SHAPE`, with the core's words. Loom's own shapes are found by name and
version with `loom_known_schema`: the manifest and the creation shape, `LifecyclePolicy`,
`zen.CapabilityAsk`, and the shapes Loom delivers to a weave, `zen.AskEnded` and
`zen.DispatchRefused` among them.

## Building and reading a value

A value is made empty for a shape and its fields are set by position, the position the shape's
fields have; a union's case is set the same way, or chosen with `loom_value_choose` when it
carries nothing. Making a value checks nothing: the gate does, later. A field is read by
position with the reader of its kind, and the status says when it holds nothing
(`LOOM_ERR_ABSENT`) or another kind (`LOOM_ERR_KIND`). A list is built with `loom_list_new` and
its `_add_` functions and given to a field; a list read out is borrowed from its value.

## Bytes, claims and the gate

`loom_serialize` writes a value's canonical bytes, and refuses with `LOOM_ERR_NOT_CONFORMING` a
value that does not conform to its own shape. `loom_parse` turns any bytes, however hostile, into
a `LoomUnverified`: a claim of a shape's name and version and nothing readable, as
[untrusted until proven](../laws/admission-laws.md) requires (GATE-01). The one way from a claim
to a value is `loom_admit`, which runs the gate against the door's shape; an open field's value
is resolved against a registry the caller passes, or refused when there is none.

```c
LoomValue* v = NULL;
LoomStatus st = loom_admit(claim, ping, NULL, &v, words);
if (st != LOOM_OK) {
    /* st is the gate's reason, LOOM_REFUSED_MISSING_FIELD say; the words say where */
}
```

The compat JSON form crosses the same way, with `loom_serialize_json` and `loom_parse_json`, and
is admitted by the same gate.

## Refusals

Every function that can fail returns a `LoomStatus`: 0 is success, and each negative status is
one cause. The gate's refusals are `LOOM_REFUSED_BASE` minus the core's `loom::ErrorKind`, one
status a reason, so a binding tells a missing field from a malformed one without reading words
(DOOR-02). A function that writes words writes the gate's own rendering, the line
`loom::Error::message()` makes. `loom_status_name` spells any status for a person. Nothing thrown
crosses: an exception inside the door becomes a status at its edge.

## What a weave describes

`loom_manifest_make` writes the `zen.Manifest` a loaded weave's `describe` slot hands its host:
the shapes it accepts, its state's shape, its ask (a `zen.CapabilityAsk` value, or none), what it
emits and the functions it provides, each input beside its output, at the manifest version the
weave's descriptor names (`loom_manifest_version()`). Every shape they nest travels with them, as
`encode_manifest` sends them. `loom_creation_make` writes the `zen.Creation` of the shape a weave
is made with, and `loom_accepted_shapes_make` the `zen.AcceptedShapes` that answers
`zen.DescribeAccepted`. Each is a value, serialized like any other.

## How the door grows

The door is linked by name, so it grows by name: a function, a struct, a constant and a status
keep their name, their signature and their meaning for ever, and a new capability is a new
function (DOOR-01). Nothing in it is read by size, unlike the dynamic ABI's tables, whose readers
reach a field by the size its writer says; a door function's signature is checked by the
platform's linker and its loader when a program is linked and loaded, so a struct the door takes
never grows, and a larger one is a new struct beside a new function.

`LOOM_C_VERSION` moves with every addition. A binding compares it with `loom_c_version()`, the
library's own, and refuses a library older than the header it was written against, which may lack
a function the binding calls.

## Closing summary

The door is Loom's core behind C names, and a weave in any language that calls C uses it for
every value it builds, reads, serializes, parses and admits. You can now link `loom::c`, make a
shape that has its C++ twin's content id, build and admit a value, read a refusal's status and
words, write a weave's manifest and creation shape, and tell what a new version of the door may
and may not change. The header, `zen/c/loom.h`, is the contract for each function; the laws are
[DOOR-01..03](../laws/door-laws.md), and the tests are `tests/test_c_door.cpp` (suite `c_door`)
and `tests/c_door/from_c.c` (`c_door_from_c`), which the installed-package witness also builds
against the package alone.
