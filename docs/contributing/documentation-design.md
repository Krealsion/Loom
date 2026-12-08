# The documentation's design

## Summary

This page gives you advice and lessons on writing documentation and code comments that meet
Loom's standard. It covers pages, code comments, and the words a program shows the person using
it: a refusal, a notice, the text of `--help`.

Everything here serves one aim: a page empowers its reader to act on its subject. The lessons
that follow from that aim, in brief:

- A page starts with a summary and ends with one.
- Each line stands on the lines before it.
- Each sentence changes what its reader would do or understand.
- An example appears where the idea is hard to see without one.
- A fact is written where its reader would look first, and linked from everywhere else.
- Text describes what can be done, in plain words and whole sentences.
- The code speaks first, and a code comment says what it cannot.

After the lessons comes a reference: where each kind of text lives, and what the checks hold.
The page ends, after its closing summary, with advice for people whose agents write for them.

### Glossary

These words carry a particular meaning on this page. Each is explained further where it is used.

- **Reader**: the person the text is for. They know how to program and they have this
  repository. What else they know depends on the page.
- **Page**: a file of documentation, such as a guide, a reference or a folder's front page.

## The aim

A page empowers its reader to act on its subject. A guide leaves its reader able to build what
it describes. A reference leaves them able to use a call correctly. A code comment leaves them
able to change a line safely.

Every lesson below is a way of serving that aim. Where two lessons seem to pull apart, follow
the one that leaves the reader more capable.

## The shape of a page

A reader meets a page's shape before any of its sentences. These lessons give a page a shape
that tells its reader where they are and what each part is for.

### Start with a summary, and end with one

The opening summary gives the reader a frame: what the page is for, what it holds, and the few
words it leans on, each in plain words. A reader then knows whether this is the page they
need, and has somewhere to put each fact as it arrives.

The closing summary says what the reader should now be able to do. It is a check as much as a
recap. A reader who is told they can now do a thing, and feels they cannot, has found either a
part worth reading again or a page that has failed. Both are worth finding.

[The page format](page-format.md) shows this shape with nothing in it but a description of each
part, ready to copy.

### Each line stands on the lines before it

A sentence uses only what the page has already said: no word the reader has yet to meet, no
pointer to another part of the page that they have to go and find, no "as explained below". A
line that needs something the page has not yet given is an issue to file and resolve.

A link to a later part is welcome where it offers more to a curious reader. It is a fault only
where the reader has to follow it to understand the sentence in front of them.

### One idea a paragraph

A paragraph makes one point, and the next paragraph makes the next. A reader with a question
then knows which paragraph it belongs to, and so does the person who answers it.

## What goes on the page

A page has room for what its reader will use. These lessons decide what earns that room.

### Each sentence changes what its reader would do or understand

A reader arrives with knowledge already present. Assume they know nothing about the topic the
page presents. Assume also the general knowledge, the expected actions and the wants of a
person who uses this part of the software. That baseline is unavoidable, so a page plans around
it: someone reading how to start the supplied host stands somewhere different from someone
reading about a [prepared replacement](../reference/prepared-replacement.md).

A sentence earns its place by moving its reader on from that baseline: they now do something
differently from what was expected, or understand something they did not. A sentence that moves
nothing is rewritten until it does, or removed. A whole page is held to the same test.

Example, from the code comment above the Switchboard's `pump_pending()`. "Pumps the pending
messages" repeats the name and moves nothing. "Dispatch the work waiting at entry, then return
how many deliveries were made" tells the reader which work counts as pending, the work already
waiting when the call began, and what the number it returns counts.

### Small in what the reader must hold

A person holds ideas, and an idea needs something familiar to attach to. A long sentence in
plain words that attaches to what the reader knows is lighter than a short one in words only
its writers know. So a page is kept small in ideas, and takes the words those ideas need.

Example, from the sandbox's header, above the function a child runs before it starts its
program. Before: "Child-side, async-signal-safe: THE EXEC-BOUNDARY DESCRIPTOR POLICY." After:
"Child-side, async-signal-safe, run immediately before `execve`: close every descriptor except
those in `keep` (strictly ascending, non-negative; a malformed list is refused, never half
applied), so the child owns only what was decided for it."

### Give an example where the idea is hard to see without one

An example carries what a description cannot: what a good sentence looks like, or where the
line falls between two cases. It earns its place when a reader who understood the words would
still be unsure what to do.

A plain idea is left to stand on its own. An example of something the reader already sees adds
lines and tells them they were not trusted to see it. Where a page can show a lesson by its own
layout, the layout is the example.

An example also earns its place where a judgment is being taught. A reader can follow a rule
about good names and still not know a good name when they see one. Several examples, the good
beside the poor, turn that judgment into something they can copy.

An example is taken from real code or a real page wherever one exists. Where the lesson is
about a change, it is a pair: the text before, and the text after.

### Write a thing where its reader would look first, and link to it from everywhere else

Each fact is written in one place: where a reader would expect to find it. Any other place a
reader might look carries a link to it. The fact is then changed in one place, and every reader
arrives at the same words.

## The words

The same fact can be worded so that it helps its reader or so that it slows them. These lessons
are about the wording of a sentence.

### Plain words, in whole sentences

A whole sentence has a subject and a verb, so the reader is told who does what. Plain words are
the ones a programmer from outside the project already uses.

A short code comment that only names the thing beside it may be a phrase: the unit of a field,
an argument, a closing brace, a numbered step of a test. `///< records held right now, in all
windows` is one. A code comment that explains, warns or closes a way is written in whole
sentences.

### Call a thing by its proper name, and explain it where it is first met

A thing has one name, and the name is used every time. The first use explains it, or links the
[terminology](../terminology.md).

A page that leans on a word of its own lists it in a glossary inside the opening summary. A
glossary is local to its page, each entry is one plain line, and the fuller meaning comes where
the page uses the word. A word earns an entry once the page uses it about three times. A word
used less is explained where it stands.

### Describe what can be done

Text tells the reader what they can do, what happens by default, and what is true. That leaves
every way open to them except the ones closed on purpose.

Where a way is closed on purpose, the text says so plainly and gives the reason: a security
fence, a law of the code, a step that would break something.

Example of a way left open. Before: "A folder has no `AGENTS.md` of its own." After: "A folder
has one front page, its `README.md`."

A sentence can sound positive and still only close a way. Before: "A sentence stays when its
reader would do or understand something differently because of it." It says when to leave a
sentence alone, and the writer has to work out what to do with the rest. After: "Each sentence
changes what its reader would do or understand. A sentence that changes nothing is rewritten
until it does, or removed."

Example of a way closed on purpose, from the bridge's reference page: "Do not bind a listener on
an interface an untrusted party can reach. Under the weaver policy, reachability is weaver
authority; under any policy, a credential crosses in the clear." The reason is given, so the
reader knows what they would expose.

### Write what is true now

A page or a code comment says how things are. Who decided, when, and what stood there before
are kept by Git, where `git log` and `git blame` answer them for any line.

## Code and its comments

The text closest to the code is the code itself: its names, and the comments beside it. These
lessons cover both.

### A name says what happens, and what a thing holds

The code speaks first. A function's name is a verb that says what the function does. A
parameter's or a field's name says what it holds, with its unit where it has one. A number that
matters has a name.

Choosing a name is a judgment, so here are several, each beside the name it replaced.

| Before | After | What the new name tells the reader |
|---|---|---|
| `pump()` | `drain_until_idle()` | that it returns only once nothing is left to deliver, where "pump" read as one bounded turn |
| `settled(ask)` | `take_settled(ask)` | that reading the answer also removes it, so a second read finds nothing |
| `one_based_index` | `label_number` | that it holds the number a person reads in a label such as `m3`, which keeps counting as old entries are let go |
| `ok` | `scheduled` | what is true when it is true: the admission was queued, which is not yet admitted |
| `kLimit` | `kMaxPendingAsks` | what the number bounds |

### A code comment says what the names cannot

A code comment adds what no name can: why the code is this way, what it has to stay, or what
cannot be seen from its line. A code comment that only makes up for a poor name is a sign to
change the name.

Example, above `parse_u64` in the lexer every text frontend shares: "It refuses a sign: `std::stoull`
accepts a leading `-` and returns the wrapped value, so `-1` would be 18446744073709551615, `#-1`
a weave that cannot exist and `await -1` eighteen quintillion turns." A tidy reader would
otherwise hand the text straight to `std::stoull`.

## Why it matters

Every lesson above answers to one reason.

### The pleasure of learning is the new power the learner can exercise

A reader comes to a page wanting to be able to do something. A page that leaves them able to do
it, and shows them how to do it well, is a pleasure to read, and they come back for the next
one. That is the reason for every lesson above.

So when you add a fact, add its use: what the reader can now do with it, and what a person who
has used it for a while would tell them.

## Where each kind of text lives

Each kind of text has one home, and a reader who knows the homes knows where to look. This
table is the map. To place a new fact, find the row whose reader would come looking for it.

| Kind of text | Its home | What it holds | Who looks there |
|---|---|---|---|
| Names and code | the source files | what happens | anyone changing the code |
| Code comments | beside the code they describe | why, what the code has to stay, what cannot be seen from the line | anyone changing that code |
| The installed headers | `include/zen/` | what each thing is, its contract, and what happens when the contract is broken | a person using Loom as a library |
| What the program says | the code that says it | what happened, and what the person can do next | a person running the program |
| The repository's front page | `README.md` | what Loom is, why it can be trusted, how to build a first weave | a newcomer |
| The vision | `zen-vision.md` | why Loom and the project it belongs to exist, in its author's own words | anyone asking what Loom is for |
| The architecture | `DESIGN.md` | the map of Loom's design: its parts in one screen, and the few rules every part keeps | a person who wants the whole before a part |
| The documentation's front page | `docs/README.md` | the first page for each kind of reader | anyone with a question |
| The router | `docs/CONTEXT.md` | each topic, sent to its reference page, its laws and its tests | anyone, a person or an agent, looking for what owns a topic |
| Guides | `docs/guides/` | how to do one thing, from start to finish | a person doing it for the first time |
| Reference | `docs/reference/` | every call and shape, exactly | a person who knows what they want |
| Laws | `docs/laws/` | each rule that several files rely on, numbered | a person about to change what a law covers |
| Decisions | `docs/decisions/` | why a choice was made | a person asking why, by a link from the place that raised the question |
| Terminology | `docs/terminology.md` | each of Loom's own words, once | anyone who meets a word they do not know |
| A folder's front page | the folder's `README.md` | what the folder is, its parts, and how to work on it | a person opening the folder |
| The contributor's guide | `CONTRIBUTING.md` | how to work on the code, with what every task needs first | a contributor |
| The contributor's pages | `docs/contributing/` | what the guide sends a contributor to: this design, taking an issue, best practices, the recommended setup | a contributor with a question the guide answers elsewhere |
| The start file | `AGENTS.md` | where an agent reads first: the contributor's guide | an agent's harness |
| Tests | `tests/` | a case's name says what it proves; its comments say why it has its shape | a person whose change turned a case red |
| Manifests | the `.txt` lists under `tests/` | the lists a check reads: the suites and entries a green run must hold, the names and values a page may use, the census | a person whose change a check refused |
| Examples | `examples/`, linked from the guides that use them | whole programs a reader copies; the build compiles each one | a person learning by doing |
| Records of a time | `docs/evidence/`, `docs/history/`, `archive/` | what was found or decided at a date, kept as written | a person asking how something came to be |
| Licensing | `LICENSE`, `LICENSING.md`, `THIRD_PARTY_NOTICES.md` | the terms the code is shared under, and the third-party code it bundles | anyone using or sharing the code |
| Commits, issues and pull requests | Git and GitHub | what a change was asked to do, and the story of what it did | a person tracing one change |

A rule that only one declaration relies on lives in that declaration's code comment. A rule
that other files rely on is a law, and a code comment names it inside a sentence that says the
rule.

### What the checks hold

A check holds what a machine can judge: a link reaches a page, a name used in a page names
something in the code, a value copied into a page equals its owner, a change called
comment-only changes no code, and a page carries no private id: a name the maintainers use
among themselves, such as the code for a phase of their work. The
[contributor's guide](../../CONTRIBUTING.md) says which names those are.

Whether words are plain, whether a line stands on the lines before it, and whether a page
leaves its reader able to act are judged by a person: a reviewer, or a fresh reader trying a
real task.

## Closing summary

This page set out one aim, that you can now write a page that empowers its reader to act on its
subject, and the lessons that serve it. Having read it, you should be equipped to do the
following:

- Open a page with a summary that frames it and names the few words it leans on, and close it
  with one a reader can check themselves against.
- Write a draft line by line and read it to find each place that leans on something not yet said.
- Judge a sentence by whether it moves its reader on from what they already knew and expected.
- Put a fact where its reader would look first, and link to it from the other places.
- Say what a reader can do, and where a way is closed, say why.

If one of these feels out of reach, the lesson that covers it is the place to read again. If it
still does after that, this page has a gap, and an issue saying where is welcome.

------------------------------------------------------------------------------------------

## When using agents

An agent can write and edit documentation, and even add to this document. Three habits help make
its work text you can accept.

- **Give it this page, the contributor's guide and the code being changed.** That is the whole
  of what a writer here has to read first.
- **Have it check each reworded sentence against what the sentence describes.** A rewrite is a
  claim about the code. A reworded code comment can read perfectly well and no longer match the
  code: a version of the sandbox's descriptor comment, the example under "Small in what the reader
  must hold", that left out "except those in `keep`" would
  describe one of the code's two cases as though it were the only one. The code decides which
  wording is true, so each rewrite is read beside it.
- **Have a fresh reader try a real task from the page.** Give a person, or an agent that has not
  seen the code, a task the page should make possible. Where they go wrong is a line to fix.

What only an agent needs on a page goes at the page's end, after the closing summary.
