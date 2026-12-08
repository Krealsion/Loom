# Designing a program

## Summary

[Writing a weave](writing-a-weave.md) makes one participant. A program is several, and this page
is about dividing one into weaves. Once you have read it, you can lay out a program's parts and
say why each part is where it is.

The page uses the words of [the mental model](mental-model.md) and of writing a weave, so read those
first: a weave, the host, a grant, a `Mail`, a turn of the bus, and the declarations a weave makes
(`Accept<...>`, `Emit<...>`, `Provides<In>`). It also uses a role, a named slot one weave holds at a
time, through which others reach whoever holds it. Each section links the law or page that owns its
rule, and [best practices](../contributing/best-practices.md#designing-a-program-on-loom) shows the
rules applied to a real program. In order, it covers:

- the host, which starts the weaves and keeps only the roots;
- splitting out each part that is useful on its own;
- the five kinds of unit a program's source is made of;
- one owner for each fact;
- who acts, and where authority comes from;
- names and addresses;
- time;
- testing;
- what to do when Loom cannot say what you need.

## A program is weaves, and the host only starts them

The host is the program that holds the `Switchboard`, the bus itself. It keeps the roots: which
weaves run, the grant each is given, and the one wait the program rests in between turns of its bus
(`loom::host::Reactor`, then `pump_pending()`). Everything else the program does is in its weaves,
and they reach one another three ways: by messages; by calls, in which a weave asks a function
another weave provides for an answer inside its own turn; and by Senses, in which a weave reads the
latest observation another chose to claim ([terminology](../terminology.md)).

Put the program's work in a weave even where the host could hold it. A weave can be replaced,
tested on its own and run by another program, and code in the host can be none of these.

The host and its weaves hold different surfaces. Holding a `Mail` is being a weave and holding the
`Switchboard` is being the host, and the two surfaces are the trust boundary
([capabilities](../reference/capabilities.md#the-grant-in-process)). The supplied host,
`loom-host`, is a host of this kind: it starts the weaves its plan names and decides what each may
do ([running Loom](running-loom.md)).

## Split out what is useful on its own

A part is split out of the program because it is useful on its own: another weave could use it, a
person could replace it, or a suite could test it alone. A part that others can build on becomes
more useful than it was inside the whole.

How far to split is a judgment, and a program need not be split as far as it could be. A piece
that is of no use alone stays inside the part it serves.

A part split out that keeps nothing and answers with what it is handed is a function, not a weave:
a provided function a weave offers (`Provides<In>`), which another weave calls inside its own turn
(`mail.call<Out>(role, In{...})`), handed its argument and nothing else
([a call](writing-a-weave.md#call-a-function-another-weave-provides),
[MSG-14](../laws/messaging-laws.md#msg-14--a-call-is-a-function-of-its-argument-alone)).

Whether a piece is a weave of its own is judged by what it is for, case by case, and no fixed test
decides it. [Identifying a provided
function](../contributing/best-practices.md#identifying-a-provided-function) gives the signs that
usually decide it, and shows them on a real program.

## Five kinds of unit

Each part of a program's source is one of five kinds, and each reaches only what its kind needs, so
that a part can be built, tested and replaced apart from the rest:

- A **weave** holds state or answers others, and speaks only through its `Mail`, which carries its
  messages, its calls and its reads of Senses.
- A **host** starts the weaves, and holds the `Switchboard`, the kernel that loads weaves, and
  `loom::host`.
- A **library** is code that several weaves share: functions of their arguments, which hold no
  state and no authority. A library that one weave uses, a third-party library included, is that
  weave's own, and what it holds is that weave's state.
- A **vocabulary** is the shapes two parties speak and nothing else, kept with the contract it
  belongs to.
- A **test** runs what it tests as the program does.

[Zengine](https://github.com/Krealsion/Zengine), a set of packages built on Loom, holds its whole
tree to these kinds, and each kind to what it may include, with a census
([five kinds](https://github.com/Krealsion/Zengine/blob/f31901f351d764edaae0403309c70c73f2e039a4/docs/architecture/README.md#every-unit-is-one-of-five-kinds)).

## One fact, one owner

Each fact the program holds has one owner, a weave, and every other part asks that owner or reads
its claim rather than keeping a copy it must keep in step. Save what was authored, what a person
or a weave chose, as the owner's declared state, which the bus snapshots and revives
([lifecycle](../reference/lifecycle.md)). Derive the rest from its live owner when it is needed.

A Sense is the latest observation its owner chose to claim, never current state
([SENSE-01](../laws/sense-laws.md#sense-01--a-claim-is-authored-observation-not-shared-state)),
and a claim Loom derives, rather than a weave authors, is made at each read from the bus's live
tables, so it is never behind them
([SENSE-08](../laws/sense-laws.md#sense-08--a-derived-claim-is-made-at-each-read-and-is-never-behind-what-it-is-made-of)).

## Who acts

The actor remains the actor. The bus stamps every message with its sender
([MSG-02](../laws/messaging-laws.md#msg-02--the-bus-stamps-the-sender)), a weave speaks as a role
only by choosing to ([MSG-07](../laws/messaging-laws.md#msg-07--role-authorship-is-explicit)), and
an answer's standing is a fact of its delivery, never of its payload
([ANS-01](../laws/answer-authority-laws.md#ans-01--answer-authority-is-the-delivery)).

Each participant acts as itself, and only as itself. A terminal session, the weave a person's
typed commands run through, sends each command as itself: one its authority does not cover is
refused, never retried as someone with more
([terminal](../reference/terminal.md#what-it-is-and-what-it-is-not)). The Weaver, the delegate a
host appoints to change a session's authority, changes it and performs nothing itself
([the Weaver](../reference/weaver.md#the-flow)).

Authority is what a grant gives, and the host gives it. A weave gains none from who wrote it, from
being loaded, or because a file named it
([where a grant comes from](../reference/capabilities.md#where-a-grant-comes-from-the-powerbox)).

## Names and addresses

- **Address by role what must outlive its holder.** A send to a role reaches whoever holds it at
  delivery, so a service can be replaced while its callers keep working
  ([MSG-04](../laws/messaging-laws.md#msg-04--role-addressing-is-destination-not-authorship),
  [replacing a service](replacing-a-service.md)).
- **Name a thing by its limits.** A name that says where a function stops warns every caller who
  reads it: `drain_until_idle()` does not return while work keeps arriving, and its name says so
  ([the drain](../terminology.md)).
- **Make the wrong path the hard one.** Give a part a surface on which the mistake cannot be
  written: a handler holds a `Mail`, which cannot do the host's work, and bytes that have not met
  the gate have no accessors
  ([GATE-02](../laws/admission-laws.md#gate-02--untrusted-until-proven)). A part that cannot
  express a mistake needs no rule against it.

## Time

A handler acts on the turn's time. Each delivery carries the time the host's wait read when it
began the turn, `mail.turn_ms()`, and the date beside it, `mail.turn_date_ms()`
([the turn's time](../decisions/the-turns-time-on-every-delivery.md)). Every delivery of one turn
is handed the same time, and a suite can move it, so a handler reads no clock of its own.

Use the time for durations and deadlines: it is read from the host's steady clock, which only moves
forward and counts from a starting point of the machine's own, so it measures within a run. Use the
date for a person and for a record kept past a restart: it is read from the calendar, which can be
set, so nothing is scheduled on it.

A time a sender writes into a shape is that sender's claim about the time, which its reader cannot
check; the turn's time is the bus's, as the sender stamp is.

## Testing it

Test a weave as the program runs it: mounted or loaded as the host does, and spoken to through its
own doors by messages and calls. A suite moves time itself, with a host loop on a `ManualClock` or
the facts it hands the bus at the start of a turn (`Switchboard::begin_turn`), so a case about a
deadline runs in no time and the same way every run ([the turn's
time](../reference/messaging.md#the-turns-time-on-a-delivery)).

## When Loom cannot say what you need

Open an issue, so that the problem is solved in Loom for every program. A workaround in one
program's host is a second mechanism no other program shares, and a problem inside Loom's
architecture is the one worth solving there ([taking an issue](../contributing/taking-an-issue.md)).

## Closing summary

A program on Loom is weaves a host starts, each part split out because it is useful on its own.
Having read this page, you should be able to:

- Keep the host to the roots: which weaves run, their grants and the one wait.
- Split out of a program each part that is useful on its own, and tell when a part is a provided
  function instead of a weave.
- Say which of the five kinds each part of its source is, and what a library holds.
- Give each fact one owner, save what was authored and derive the rest.
- Address by role what outlives its holder, and take authority only from a grant the host gives.
- Keep each participant acting as itself, speaking as a role only by choosing to.
- Act on the turn's time, and test a weave as the program runs it, moving time in the suite.

If one of these feels out of reach, its section is the place to read again, and [identifying a
provided function](../contributing/best-practices.md#identifying-a-provided-function) shows the
split on a real program. If it still does after that, this page has a gap, and an issue saying
where is welcome.
