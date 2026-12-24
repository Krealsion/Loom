# Terminology — the canonical vocabulary

One definition per term; every other document links here rather than redefining it. Each row
names the page that holds the term's exact meaning. Terms of packages built on Loom, such as
Zengine's Timer, are defined in their own repositories.

| Term | Meaning | Normative home |
|---|---|---|
| **Loom** | the substrate: gate, bus, kernel, isolation, console. The Loom is everyone's | [reference/](reference/) |
| **`loom::`** | Loom's one root namespace. A few areas are nested in it, each named after the headers it holds: `loom::host` for `zen/host/`, `loom::observe`, `loom::session` and `loom::runs` for theirs, and `loom::link` for `zen/bridge/link.hpp` | [the installed headers](../include/zen/) |
| **weave** | the unit of authorship-that-composes: a bus participant, native or loaded, whole and part at once | [guides/writing-a-weave.md](guides/writing-a-weave.md) |
| **weaver (human)** | the person who writes and runs weaves and drives a host's console; the weave a host treats as that person is the **weaver seat**. Persistent human identity remains separate from runtime authority | [reference/known-seams.md](reference/known-seams.md#deferred-with-intent-the-standing-trigger-map) |
| **`loom::Weaver`** | an ordinary policy delegate, host-appointed to administer one session's message authority within a ceiling; the session performs its own actions | [reference/weaver.md](reference/weaver.md) |
| **schema / shape** | a frozen `(name, version)` + fields; identity = content-id | [reference/values-and-admission.md](reference/values-and-admission.md) |
| **the gate / admission** | `admit()`, the sole conformance authority at every boundary | [laws/admission-laws.md](laws/admission-laws.md) |
| **`Unverified`** | parsed-but-unproven bytes; says only what it claims to be, no accessor for its data | [reference/values-and-admission.md](reference/values-and-admission.md) |
| **grant** | a weave's authorization: which shapes it may send where. Default empty | [reference/capabilities.md](reference/capabilities.md) |
| **`Mail` / `WeaveBus`** | the only bus a handler holds: stamps the weave's identity, routes gated | [reference/messaging.md](reference/messaging.md) |
| **role** | a named singleton capability slot; sends resolve to its holder at delivery. Destination, never authorship | [laws/messaging-laws.md](laws/messaging-laws.md) (MSG-04) |
| **role authorship** | a delivery fact: the sender deliberately spoke *as* a role it held, verified by Loom at the authorship moment (`as_role` / `authored_from_role`). Holding attaches nothing | [laws/messaging-laws.md](laws/messaging-laws.md) (MSG-07) |
| **publish** | fan-out to alive, unsealed, accept-matching weaves chosen at enqueue | [laws/messaging-laws.md](laws/messaging-laws.md) (MSG-06) |
| **ask** | a delivered request whose handler holds one answer opportunity | [laws/answer-authority-laws.md](laws/answer-authority-laws.md) (ANS-01) |
| **answer** | the one authorized response to an ask; provenance is a delivery fact (`answers_ask()`) | [laws/answer-authority-laws.md](laws/answer-authority-laws.md) |
| **deferred answer** | the same one right, retained by the exact incarnation that earned it; bounded Loom-wide (64) | [laws/answer-authority-laws.md](laws/answer-authority-laws.md) (ANS-02) |
| **correlation** | a conversation-naming number; identifies, never authenticates | [laws/answer-authority-laws.md](laws/answer-authority-laws.md) (ANS-05) |
| **call** | a weave asking, inside its own turn, for what a function another weave provides makes of one argument: `mail.call<Out>(role, In{...})`, resolved to the role's holder at that moment. It needs a call rule, delivers nothing, and ends with the answer or a `loom::CallRefusal` | [reference/messaging.md](reference/messaging.md#calls-a-function-of-its-argument-alone) (MSG-14) |
| **provided function** | a function a weave offers others to call, named by its argument's shape: `Provides<In>` beside a static `Out provide(const In&)`, held by the bus as a `loom::ProvidedFunction`. Handed the argument the gate admitted and nothing else: no instance, no bus, no claim | [reference/messaging.md](reference/messaging.md#calls-a-function-of-its-argument-alone) (MSG-14) |
| **life / incarnation** | two counters: a life ends at death; an incarnation ends at code replacement behind a stable id | [reference/lifecycle.md](reference/lifecycle.md) |
| **lifecycle authority** | the host-minted, board-relative capability to attest lifecycle facts | [laws/lifecycle-laws.md](laws/lifecycle-laws.md) (LIFE-04) |
| **`zen.Activated`** | Loom's authenticated statement that a new incarnation committed at this address — exactly that | [laws/lifecycle-laws.md](laws/lifecycle-laws.md) (LIFE-01) |
| **sealed candidate** | a loaded, real weave with no public standing, conversing only with its coordinator | [laws/replacement-laws.md](laws/replacement-laws.md) (PR-01) |
| **incumbent** | the current role holder a replacement names; never told, live throughout | [reference/prepared-replacement.md](reference/prepared-replacement.md) |
| **candidate** | the sealed would-be successor | [reference/prepared-replacement.md](reference/prepared-replacement.md) |
| **initiator** | the participant that begins a prepared replacement or a joint publication, commits or ends it, and owns its outcome; a lifecycle initiator commits a new incarnation and attests its activation | [reference/prepared-replacement.md](reference/prepared-replacement.md), [reference/joint-publication.md](reference/joint-publication.md) |
| **coordinator** | the participant that prepares the candidate and offers its answer | [reference/prepared-replacement.md](reference/prepared-replacement.md) |
| **prepared replacement** | the verified-successor ceremony: seal → transaction → readiness → admission | [reference/prepared-replacement.md](reference/prepared-replacement.md) |
| **Preparing / Ready / AdmissionPending / Committed / Aborted** | the transaction states; `AdmissionPending` = scheduled, world unchanged | [laws/replacement-laws.md](laws/replacement-laws.md) (PR-07) |
| **admission** | the one dispatch that moves topology *and* delivers activation, as one event | [laws/replacement-laws.md](laws/replacement-laws.md) (PR-08) |
| **graceful swap / the letter** | the legacy continuity ceremony: `PrepareShutdown` → `Bequest`/`ClaimBequest`, talking to the outgoing holder | [reference/lifecycle.md](reference/lifecycle.md) |
| **Sense / latest claim** | a deliberate immutable claim of the latest observation a participant made available; read synchronously, by value, carrying truthful authorship. Never "current state" | [reference/senses.md](reference/senses.md) (SENSE-01) |
| **claim-set / `Claims<...>`** | the Senses a weave declares it can claim; registered at mount, enforced at claim time. Not `Accept`, not `Emit` | [laws/sense-laws.md](laws/sense-laws.md) (SENSE-04) |
| **observe rule** | the grant rule authorizing a reader to pull a shape's latest claim; absent by default, never a send rule | [laws/sense-laws.md](laws/sense-laws.md) (SENSE-05) |
| **derived claim** | a role claim whose value Loom makes at each read from the bus's live tables, by the derivation its claim named through the host's door; nothing stored, so never behind them. Loom's participants claim is one | [laws/sense-laws.md](laws/sense-laws.md) (SENSE-08) |
| **revision** | monotonic per Sense key; orders replacement of *that* claim. Not a clock, not comparable across keys | [reference/senses.md](reference/senses.md) |
| **joint publication** | an operation, coordinated by an initiator holding a host-minted `JointAuthority`, in which several claimants' offered values are exchanged into their claim records in one protected step | [reference/joint-publication.md](reference/joint-publication.md) (SENSE-06/07) |
| **showing / application** | after a joint commit, each claimant is shown its published value once before it runs again; what that came to — Applied, Declined, Failed, Lost — is recorded, attributed and never assumed. Publication is not application | [laws/sense-laws.md](laws/sense-laws.md) (SENSE-06) |
| **held** | a claimant whose showing failed: deliveries refused `ApplicationFailed`, ordinary snapshot refused, hook never re-run; repaired by a reload or a removal, never retried | [reference/joint-publication.md](reference/joint-publication.md#the-hold-and-diagnostic-access) |
| **release (of a record)** | the initiator's explicit retirement of a joint operation's terminal record; until then the record is kept, and a queued notice is not consumption | [laws/sense-laws.md](laws/sense-laws.md) (SENSE-07) |
| **authored handoff** | the domain pattern by which one incarnation's meaning deliberately becomes a successor's: boundary → final value → authored migration → prepared replacement. Not a Loom API | [reference/handoff.md](reference/handoff.md) (HANDOFF-01) |
| **migrator** | an ordinary, temporary weave that transforms one schema identity into another; inspectable, testable, versioned, refusable, attributable, and unloaded afterwards | [laws/handoff-laws.md](laws/handoff-laws.md) (HANDOFF-01) |
| **handoff boundary** | an ordinary domain message at an exact FIFO position, after which the domain's declared policy applies. Loom gives it no standing | [laws/handoff-laws.md](laws/handoff-laws.md) (HANDOFF-02) |
| **bounded turn** | `pump_pending()`: exactly the backlog present at entry, then control returns; work enqueued during the turn waits for the next. The ordinary host-loop operation | [laws/messaging-laws.md](laws/messaging-laws.md) (MSG-09) |
| **drain** | `drain_until_idle()`: keep dispatching until the queue is empty, counting work enqueued mid-turn as its own. Unbounded by contract — under a perpetual service it does not return, and the name is where that is said. There is no `pump()` or `run()` | [laws/messaging-laws.md](laws/messaging-laws.md) (MSG-09) |
| **adoption** | one weave handed from one Kernel to another in the same process, to that Kernel once: its one-time offer (`loom::AdoptionOffer`), the giver's release to it (`loom::Released`, a move of the live weave or a copy revived from its state) and its `adopt`, whole or not at all. Between two copies of Loom, built apart, the release crosses by a C door (`ZenHandOver`) | [reference/kernel.md](reference/kernel.md#handing-a-weave-to-another-kernel) (KERN-06) |
