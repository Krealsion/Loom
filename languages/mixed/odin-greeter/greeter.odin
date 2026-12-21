// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The Odin greeter, role `odin.greeter`: it answers a Greet at once, and a Relay by asking the
// greeter the Relay names and answering with what that one said. Its answer right waits for the
// far answer as a deferred answer, matched to it by the ask's own correlation.
package greeter

import "core:fmt"
import loom "../../odin/loom"

Greet :: struct { name: string }
Greeting :: struct { text: string }
Relay :: struct { name: string, to: string }

// An ask in flight for a Relay: the correlation the ask carries, the attempt its ticket named,
// and the answer right it waits to spend.
Pending :: struct {
	correlation: u64,
	attempt:     u64,
	answer:      loom.Deferred_Answer,
}

Greeter :: struct {
	greeted: i64,
	relayed: i64,
	next:    u64              `loom:"-"`,
	pending: [dynamic]Pending `loom:"-"`,
}

on_greet :: proc(g: ^Greeter, greet: Greet, mail: ^loom.Mail) {
	g.greeted += 1
	loom.answer(mail, Greeting{text = fmt.tprintf("hello %s, from Odin", greet.name)})
}

on_relay :: proc(g: ^Greeter, relay: Relay, mail: ^loom.Mail) {
	right := loom.defer_answer(mail)
	if right.token == 0 {
		return // asked by no one who can be answered
	}
	g.next += 1
	t := loom.ask_role(mail, relay.to, Greet{name = relay.name}, g.next)
	if !loom.ok(t) {
		loom.answer_deferred(right, mail, Greeting{text = fmt.tprintf("Odin could not ask %s", relay.to)})
		return
	}
	append(&g.pending, Pending{correlation = g.next, attempt = t.attempt, answer = right})
}

on_greeting :: proc(g: ^Greeter, greeting: Greeting, mail: ^loom.Mail) {
	if !loom.answers_ask(mail) {
		return // not the answer to an ask of this weave's: ordinary speech, kept to nobody
	}
	for p, i in g.pending {
		if p.correlation == mail.correlation {
			loom.answer_deferred(p.answer, mail, Greeting{text = fmt.tprintf("Odin relays: %s", greeting.text)})
			unordered_remove(&g.pending, i)
			g.relayed += 1
			return
		}
	}
}

on_ended :: proc(g: ^Greeter, ended: loom.Ask_Ended, mail: ^loom.Mail) {
	if !loom.ask_ended(mail) {
		return
	}
	for p, i in g.pending {
		if fmt.tprintf("%v", p.attempt) == ended.attempt {
			loom.answer_deferred(p.answer, mail, Greeting{text = fmt.tprintf("Odin's ask of %s ended unanswered", ended.role)})
			unordered_remove(&g.pending, i)
			return
		}
	}
}

release :: proc(g: ^Greeter) {
	delete(g.pending)
}

@(export)
zen_weave_abi :: proc "c" () -> ^loom.Weave_Abi {
	return loom.export_weave(Greeter,
		accepts = {
			loom.accept(Greet, on_greet),
			loom.accept(Relay, on_relay),
			loom.accept(Greeting, on_greeting),
			loom.accept(loom.Ask_Ended, on_ended),
		},
		emits = {Greeting, Greet},
		release = release)
}
