// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Asks the role a Go names, personally or as a role it holds, and counts what came back: an
// answer by Loom's word, anything else, and an ask's end.
package asker

import loom "../../../../loom"
import s "../shapes"

on_go :: proc(h: ^s.Heard, go: s.Go, mail: ^loom.Mail) {
	t: loom.Ticket
	if go.as_role != "" {
		t = loom.ask_role(loom.as_role(mail, go.as_role), go.role, s.Ping{seq = go.seq})
	} else {
		t = loom.ask_role(mail, go.role, s.Ping{seq = go.seq})
	}
	if loom.ok(t) {
		h.asked += 1
	} else {
		h.refused += 1
	}
}

on_pong :: proc(h: ^s.Heard, pong: s.Pong, mail: ^loom.Mail) {
	if loom.answers_ask(mail) {
		h.answered += 1
	} else {
		h.unsolicited += 1
	}
}

on_ended :: proc(h: ^s.Heard, ended: loom.Ask_Ended, mail: ^loom.Mail) {
	if loom.ask_ended(mail) {
		h.ended += 1
	}
}

@(export)
zen_weave_abi :: proc "c" () -> ^loom.Weave_Abi {
	return loom.export_weave(s.Heard,
		accepts = {loom.accept(s.Go, on_go), loom.accept(s.Pong, on_pong), loom.accept(loom.Ask_Ended, on_ended)},
		emits = {s.Ping})
}
