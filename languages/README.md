# Weaves in other languages

## Summary

A weave is usually written in C++, but the host that loads it reads only a C table and bytes, so
a weave can be written in any language that calls C and builds a shared library. This folder holds
each such language's support, one folder a language, beside a demo of weaves in several languages
on one bus. Each language reaches Loom's core through [the C door](../docs/reference/c-door.md), so
its weaves build, read and check every value with Loom's own code, and a shape written in it has
the content id its C++ twin has.

After this page you know what each folder holds, how Loom's build decides whether to build a
language, and how to run the mixed-language demo.

## What is here

| folder | what it holds |
|---|---|
| [`odin/`](odin/README.md) | weaves written in [Odin](https://odin-lang.org): the `loom` package a weave imports, Loom's examples written in Odin, and the witnesses that hold an Odin weave to its C++ twin |
| `mixed/` | the mixed-language demo: an Odin greeter and a C++ greeter on one session, asked from Python |

A language's folder builds on its own against an installed Loom (its README says how), and the
package installs this folder as `share/loom/languages`, which `find_package(loom)` names as
`LOOM_LANGUAGES_DIR`.

## How Loom's build treats a language

Loom's build adds a language where the kernel is built and the language's compiler is found, and
otherwise says it is absent, by name, and builds Loom without it. Nothing in Loom's default build
needs another language's compiler.

- **Odin**: built where `LOOM_ODIN_COMPILER` names an Odin compiler, or `odin` is on `PATH`. Its
  entries (`odin_parity`, `odin_hostile`, `odin_abi_mirror` and the three examples) ride the gate
  `odin`.
- **The demo**: built where Odin is, and run where the session tooling has Python as well. Its
  entry, `languages_together`, rides the gate `mixed`.

A gate that is off declares its entries absent, never passed (`tests/entry_population.txt`): a
build that found no Odin compiler says so, and its green says nothing about Odin.

## The mixed-language demo

Three languages, one bus. A session host, `loom-host --serve`, loads an Odin weave holding the role
`odin.greeter` and a C++ weave holding `cpp.greeter`; a Python tool, run by the session's run
manager, asks each for a `Greet`, and each answers at once. Then it asks each for a `Relay`
through the other: the greeter asked keeps its answer right as a deferred answer, asks the other
greeter, and spends that right when the other's answer arrives. Every answer is Loom's attested
answer to the exact ask that caused it.

```text
odin.greeter: hello Python, from Odin
cpp.greeter: hello Python, from C++
odin.greeter: Odin relays: hello Python, from C++
cpp.greeter: C++ relays: hello Python, from Odin
```

`mixed/demo.py` sets the session up and runs the tool: the boot plan (the run manager and the
two greeters), the catalog (the `languages` tool package in `mixed/tools/`), and the weaver's
decisions, typed at the host's console as a person would type them. Loom's build runs it as
`languages_together`; by hand, with a built Loom:

```sh
python3 languages/mixed/demo.py --host build/loom-host --runs build/session-tools/loom-runs.so \
    --runtime build/session-tools/python --odin-greeter build/languages/weaves/odin-greeter.so \
    --cpp-greeter build/languages/weaves/cpp-greeter.so --work <a folder on ext4 or NTFS>
```

The Python tool reaches the greeters as any session client does, through the session's door and
under the grant its package asks for and the weaver allowed; the greeters are loaded weaves, held
to the same gate and grants whatever language they are written in
([sessions](../docs/guides/sessions.md)).

## Closing summary

Each folder here is one language's support, built where its compiler is found and declared absent
where it is not, and `mixed/` shows several languages answering one another on one bus. You can now
find a language's package and examples, tell from a build's output whether a language was built,
and run the demo. The C door's reference says what a new language's support owes Loom, and
[the Odin folder](odin/README.md) is a whole example of one.
