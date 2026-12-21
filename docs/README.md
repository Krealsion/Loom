# Loom documentation

**I want to run it.** [From nothing to a running weave](guides/running-loom.md) —
install Loom, start the supplied host, build a weave of your own and run it under
authority you chose. The prerequisites are [a compiler and CMake](guides/tools.md),
and that page says which ones and where to get them.

**I want it to keep working while I am away.** [A session that outlives its
client](guides/sessions.md) — keep a host running, attach and leave from a CLI or
Python, and start named runs of editable Python tools that you can inspect later.
[Six narrower questions, routed](guides/session-tools-map.md) — start/return, find a
capability, act on a target, read a result, recover or finish, extend the harness —
each to the page section that already answers it.

**I am new.** Start with the [mental model](guides/mental-model.md), then
[write your first weave](guides/writing-a-weave.md) — working code in two
pages, no history required. When a program needs more than one,
[designing a program](guides/designing-a-program.md) says how to divide it.

**I am implementing something.**
[Messaging](guides/messaging.md) ·
[dynamic weaves](guides/dynamic-weaves.md) ·
[replacing a service](guides/replacing-a-service.md).
Timers are not Loom's: they belong to the Timer package of
[Zengine](https://github.com/Krealsion/Zengine), which documents it. No page here names a path
into another repository, so this tree reads whole from a Loom clone alone; that is the narrow
case of the rule in [CONTRIBUTING.md](../CONTRIBUTING.md#comments-and-documents) that a public
repository names no path outside itself.

**I need exact semantics.** [reference/](reference/) — one page per subsystem:
[values & admission](reference/values-and-admission.md),
[messaging](reference/messaging.md), [lifecycle](reference/lifecycle.md),
[capabilities](reference/capabilities.md), [kernel](reference/kernel.md),
[prepared replacement](reference/prepared-replacement.md),
[dynamic ABI](reference/dynamic-abi.md), [the C door](reference/c-door.md)
(and the languages built on it, [languages/](../languages/README.md)),
[bridge](reference/bridge.md),
[weaver](reference/weaver.md), [terminal](reference/terminal.md),
[senses](reference/senses.md),
[joint publication](reference/joint-publication.md),
[observation](reference/observation.md), [history](reference/history.md),
[bounds](reference/bounds.md),
[known seams](reference/known-seams.md). Words are defined once, in the
[terminology index](terminology.md).

**I am about to expose something.** Two pages carry the trust boundaries, and
both say plainly what they do *not* claim:
[capabilities](reference/capabilities.md) (in-process trust, the OS sandbox,
the exec boundary) and [bridge](reference/bridge.md) (the crossing between two
hosts — **the host's policy admits, and the transport is plain**).

**I am writing a request handler.** [RoleRequest and AskBook](reference/messaging.md#one-role-addressed-request)
cover attempt tracking, authenticated answers and explicit local settlement.

**I am debugging behavior.** [guides/diagnostics.md](guides/diagnostics.md)
first; the invariants themselves are the [laws](laws/README.md) — small, named
(`GATE`, `MSG`, `ANS`, `LIFE`, `PR`, `SENSE`, `HANDOFF`, `KERN`, and `POP` for what a
green *test* run means), each stating what it does *not* mean.

**I need to know why.** [decisions/](decisions/README.md) for the choices that
would otherwise be re-litigated; [history/](history/README.md) for the frozen
manuscripts and the record of how Loom came to be this way.

**I want experimental evidence.** [evidence/](evidence/README.md) — Night Lab
and the audits: what real applications discovered, distinct from what the API
promises.

**I want to change Loom.** [Taking an issue](contributing/taking-an-issue.md) goes from an
issue labelled `ready` to a pull request ready to merge, and
[best practices](contributing/best-practices.md) says what good work looks like here, subsystem
by subsystem, each practice pointing at the law, page or check that owns it.

Machine collaborators: start at [CONTEXT.md](CONTEXT.md).
