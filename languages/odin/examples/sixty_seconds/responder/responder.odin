// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Loom's sixty seconds of weave, the responder: it accepts Ping, may emit Pong, and keeps a
// Count as its state. Its reply goes to the reply address the Ping carried.
package responder

import loom "../../../loom"

Ping :: struct { seq: i64 }
Pong :: struct { seq: i64 }
Count :: struct { handled: i64 }

on_ping :: proc(count: ^Count, ping: Ping, mail: ^loom.Mail) {
	count.handled += 1
	loom.reply(mail, Pong{seq = ping.seq})
}

@(export)
zen_weave_abi :: proc "c" () -> ^loom.Weave_Abi {
	return loom.export_weave(Count, accepts = {loom.accept(Ping, on_ping)}, emits = {Pong})
}
