// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Loom's heartbeat, the responder: a typed handler, its snapshot and revival derived from its
// state struct.
package responder

import "core:fmt"
import loom "../../../loom"

Ping :: struct { seq: i64 }
Pong :: struct { seq: i64 }
Count :: struct { handled: i64 }

on_ping :: proc(count: ^Count, ping: Ping, mail: ^loom.Mail) {
	count.handled += 1
	fmt.println("  responder handled Ping", ping.seq)
	loom.reply(mail, Pong{seq = ping.seq}) // echo the seq back as a Pong
}

@(export)
zen_weave_abi :: proc "c" () -> ^loom.Weave_Abi {
	return loom.export_weave(Count, accepts = {loom.accept(Ping, on_ping)}, emits = {Pong})
}
