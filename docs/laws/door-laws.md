# C door laws (DOOR)

Reference: [the C door](../reference/c-door.md). These laws hold the door that lets a program in
another language reach Loom's core, so that a binding written against it today still links and
still means the same thing against a later Loom, and so that the door never becomes a second Loom.

## DOOR-01 — The door grows only by addition

LAW — A function, a struct, a constant and a status of `zen/c/loom.h`, once published, keep
their name, their signature and their meaning. A new capability is a new name, and
`LOOM_C_VERSION` moves with it. The library exports its `loom_*` functions and nothing else.

MEANS
- a binding written against one version of the header links against every later library and
  calls the same thing by the same name;
- a struct the door takes never grows: a larger one is a new struct, taken by a new function, so
  no reader reaches a field by a size its writer says;
- no symbol of the core or of a C++ runtime inside the library is visible to another image, so
  none binds to or interposes with another image's copy of Loom.

DOES NOT MEAN
- that the dynamic ABI follows this rule: its tables are read by size and grow by appending
  ([dynamic-abi](../reference/dynamic-abi.md#compatibility-discipline)). The door is linked by
  name, and the platform's loader is its reader;
- that an older library runs a newer binding: a binding compares `loom_c_version()` with the
  header it was written against and refuses an older library.

PROVEN BY — `src/c/exports.map` (ELF), `LOOM_C_API` (PE); suite `c_door` (`tests/test_c_door.cpp`,
the version read back) and `c_door_from_c` (`tests/c_door/from_c.c`, the header compiled as C99).
That no other symbol is exported is true by construction, not yet pinned.

## DOOR-02 — Nothing thrown crosses the door, and each refusal is a status of its own

LAW — Every door function that can fail answers with a `LoomStatus`, and no exception leaves the
library. A refusal of the gate is `LOOM_REFUSED_BASE` minus the core's `loom::ErrorKind`, one
status a reason, and the words it writes are the gate's own.

MEANS
- a binding tells a missing field, a malformed field, a mismatched shape and every other reason
  apart by the status alone, and shows its person the gate's own sentence;
- forged, truncated or random bytes parsed and admitted through the door come back as a gate
  status, never a crash and never a value;
- a status the binding does not know reads as a refusal, never as success.

DOES NOT MEAN
- that every status is the gate's: the door's own misuse (a null handle, an index past the end, a
  field read as another kind) has statuses of its own, apart from the gate's;
- that a refusal leaves a value behind: a refused admission hands back none.

PROVEN BY — suite `c_door` (`tests/test_c_door.cpp`): each gate reason as its own status, ten of
them, none shared; forged bytes, every truncation and every byte flipped, refused as gate statuses.

## DOOR-03 — The door is the core's own code

LAW — Every schema the door makes, value it serializes, claim it parses and admission it
judges is the core's: `loom::SchemaBuilder`, `loom::serialize`, `loom::parse` and `loom::admit`.
The door, and a binding that uses it, hold no second wire format, schema identity or gate.

MEANS
- a shape made through the door has the content id of its C++ definition, and a value built
  through it has the bytes `loom::serialize` writes for the same value;
- the manifest, the creation shape and the self-description answer written through the door are
  the bytes Loom's C++ export layer writes for the same declaration;
- a weave written in another language through a binding is one Loom participant among others: the
  host reads it through the dynamic ABI and admits what it says through its own gate.

DOES NOT MEAN
- that a binding is trusted: a weave in another language is loaded and granted as any loaded weave
  is, and runs in the host's address space as any in-process library does
  ([dynamic weaves](../guides/dynamic-weaves.md#what-loading-it-in-process-means)).

PROVEN BY — suite `c_door` (`tests/test_c_door.cpp`): content ids, value bytes, manifest,
creation and accepted-shapes bytes compared with the core's for the same declaration.
