// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Answers a Ping with Loom's word, and publishes it besides; keeps what the delivery said of
// itself.
package answerer

import "core:strings"
import loom "../../../../loom"
import s "../shapes"

on_ping :: proc(c: ^s.Count, ping: s.Ping, mail: ^loom.Mail) {
	c.handled += 1
	delete(c.authored)
	delete(c.addressed)
	c.authored = strings.clone(mail.authored_role)
	c.addressed = strings.clone(mail.addressed_role)
	_, c.turn_known = loom.turn_ms(mail)
	loom.answer(mail, s.Pong{seq = ping.seq})
	loom.publish(mail, s.Pong{seq = -ping.seq})
}

@(export)
zen_weave_abi :: proc "c" () -> ^loom.Weave_Abi {
	return loom.export_weave(s.Count, accepts = {loom.accept(s.Ping, on_ping)}, emits = {s.Pong})
}
