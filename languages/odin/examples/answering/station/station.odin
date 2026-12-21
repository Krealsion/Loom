// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Loom's answering example, the station: if the oven is already hot it answers at once; else it
// turns its one answer right into a deferred one and spends it when the oven catches up. What it
// keeps between deliveries and no snapshot carries is tagged `loom:"-"`.
package station

import loom "../../../loom"

Prepare_Station :: struct { heat: i64 }
Oven_Hot :: struct { heat: i64 }
Station_Ready :: struct { heat: i64 }
Nothing :: struct {
	n:       i64,
	warmth:  i64                  `loom:"-"`,
	needed:  i64                  `loom:"-"`,
	pending: loom.Deferred_Answer `loom:"-"`,
}

on_prepare :: proc(s: ^Nothing, ask: Prepare_Station, mail: ^loom.Mail) {
	if ask.heat <= s.warmth {
		loom.answer(mail, Station_Ready{heat = s.warmth}) // THE authorized answer, immediately
		return
	}
	s.needed = ask.heat
	s.pending = loom.defer_answer(mail) // the same one right, retained for later
}

on_oven :: proc(s: ^Nothing, oven: Oven_Hot, mail: ^loom.Mail) {
	s.warmth = oven.heat
	if s.pending.token != 0 && s.warmth >= s.needed {
		loom.answer_deferred(s.pending, mail, Station_Ready{heat = s.warmth})
		s.pending = {}
	}
}

@(init)
shapes :: proc "contextless" () {
	loom.declare(Prepare_Station, "PrepareStation")
	loom.declare(Oven_Hot, "OvenHot")
	loom.declare(Station_Ready, "StationReady")
}

@(export)
zen_weave_abi :: proc "c" () -> ^loom.Weave_Abi {
	return loom.export_weave(Nothing,
		accepts = {loom.accept(Prepare_Station, on_prepare), loom.accept(Oven_Hot, on_oven)},
		emits = {Station_Ready})
}
