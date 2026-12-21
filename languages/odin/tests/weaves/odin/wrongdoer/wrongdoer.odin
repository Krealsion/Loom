// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Does what it may not, and keeps what each act came to: a send with no grant (1), an answer
// already spent (2), an ask by a weave that does not accept zen.AskEnded (3) and speech as a role
// it does not hold (4).
package wrongdoer

import loom "../../../../loom"
import s "../shapes"

record :: proc(o: ^s.Outcomes, act: i64, t: loom.Ticket) {
	append(&o.acts, act)
	append(&o.queued, loom.ok(t) ? 1 : 0)
	append(&o.refusals, i64(t.refusal))
}

on_try :: proc(o: ^s.Outcomes, try: s.Try, mail: ^loom.Mail) {
	target := loom.Weave_Id(try.target)
	switch try.act {
	case 1:
		record(o, 1, loom.send(mail, target, s.Ping{seq = 1}))
	case 3:
		record(o, 3, loom.ask(mail, target, s.Ping{seq = 3}))
	case 4:
		record(o, 4, loom.send(loom.as_role(mail, "nobody"), target, s.Ping{seq = 4}))
	}
}

on_ping :: proc(o: ^s.Outcomes, ping: s.Ping, mail: ^loom.Mail) {
	record(o, 2, loom.answer(mail, s.Pong{seq = ping.seq}))
	record(o, 2, loom.answer(mail, s.Pong{seq = ping.seq}))
}

@(export)
zen_weave_abi :: proc "c" () -> ^loom.Weave_Abi {
	return loom.export_weave(s.Outcomes,
		accepts = {loom.accept(s.Try, on_try), loom.accept(s.Ping, on_ping)},
		emits = {s.Ping, s.Pong})
}
