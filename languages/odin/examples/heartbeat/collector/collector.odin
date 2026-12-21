// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Loom's heartbeat, the collector.
package collector

import "core:fmt"
import loom "../../../loom"

Pong :: struct { seq: i64 }
Count :: struct { handled: i64 }

on_pong :: proc(count: ^Count, pong: Pong, mail: ^loom.Mail) {
	count.handled += 1
	fmt.println("  collector handled Pong", pong.seq)
}

@(export)
zen_weave_abi :: proc "c" () -> ^loom.Weave_Abi {
	return loom.export_weave(Count, accepts = {loom.accept(Pong, on_pong)})
}
