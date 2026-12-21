// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Loom's answering example, the chef: it asks the station to prepare, and checks Loom's own word
// that what comes back answers its ask, rather than trusting a shape or a correlation.
package chef

import "core:fmt"
import loom "../../../loom"

Go :: struct { heat: i64 } // the host's nudge: "chef, place your order for this heat"
Prepare_Station :: struct { heat: i64 }
Station_Ready :: struct { heat: i64 }
Nothing :: struct { n: i64 }

on_go :: proc(_: ^Nothing, go: Go, mail: ^loom.Mail) {
	// MY speech, so the answer right binds to me.
	loom.send_to_role(mail, "station", Prepare_Station{heat = go.heat})
}

on_ready :: proc(_: ^Nothing, ready: Station_Ready, mail: ^loom.Mail) {
	// Loom's word that this delivery answers MY ask, not a lookalike.
	fmt.printfln("%v: station at heat %v", loom.answers_ask(mail) ? "answered" : "unsolicited", ready.heat)
}

@(init)
shapes :: proc "contextless" () {
	loom.declare(Prepare_Station, "PrepareStation")
	loom.declare(Station_Ready, "StationReady")
}

@(export)
zen_weave_abi :: proc "c" () -> ^loom.Weave_Abi {
	return loom.export_weave(Nothing,
		accepts = {loom.accept(Go, on_go), loom.accept(Station_Ready, on_ready)},
		emits = {Prepare_Station})
}
