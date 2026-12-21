# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (c) 2026 Joshua DeMoss
"""Python asks two weaves written in other languages, Odin and C++, on one bus: each for a Greet,
answered at once, and each for a Relay, answered only once the other greeter has answered it in
turn. Every answer is Loom's attested answer to this run's own ask, and names who spoke."""


def run(ctx):
    said = []
    for role, language in (("odin.greeter", "Odin"), ("cpp.greeter", "C++")):
        ctx.step("greet " + role)
        answer = ctx.ask(role, "Greet", {"name": "Python"})
        expected = "hello Python, from " + language
        ctx.check(answer["text"] == expected, "%s said %r, not %r" % (role, answer["text"], expected))
        said.append("%s: %s" % (role, answer["text"]))
    for role, through, first, second in (("odin.greeter", "cpp.greeter", "Odin", "C++"),
                                         ("cpp.greeter", "odin.greeter", "C++", "Odin")):
        ctx.step("relay %s through %s" % (role, through))
        answer = ctx.ask(role, "Relay", {"name": "Python", "to": through})
        expected = "%s relays: hello Python, from %s" % (first, second)
        ctx.check(answer["text"] == expected, "%s said %r, not %r" % (role, answer["text"], expected))
        said.append("%s: %s" % (role, answer["text"]))
    ctx.produce("together.txt", ("\n".join(said) + "\n").encode("utf-8"))
    return "four answers from two languages, two of them relayed through the other"
