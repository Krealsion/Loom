// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Made with a Setup, or refusing its making in words; a state of every kind a field holds; a
// lifecycle policy of its own; an ask of its host; and a function it provides, Add to Sum.
package maker

import "core:strings"
import loom "../../../../loom"
import s "../shapes"

make_from :: proc(m: ^s.Made, setup: s.Setup) -> (refusal: string) {
	if setup.start < 0 {
		return "a start below zero"
	}
	m.count = setup.start
	m.label = strings.clone(setup.label)
	m.color = .green
	m.step = s.Moved{dx = 0.5}
	m.marks = make([]s.Mark, 2)
	m.marks[0] = s.Mark{at = 1, tags = {}}
	tags := make([]string, 2)
	tags[0] = "x"
	tags[1] = "y"
	m.marks[1] = s.Mark{at = 2, tags = tags}
	m.raw = make([]u8, 3)
	m.raw[0], m.raw[1], m.raw[2] = 0, 255, 7
	return ""
}

on_bump :: proc(m: ^s.Made, bump: s.Bump, mail: ^loom.Mail) {
	m.count += bump.by
	m.note = "bumped"
	m.step = s.Stopped{}
	m.color = .blue
}

add :: proc(a: s.Add) -> s.Sum {
	return s.Sum{value = a.a + a.b}
}

@(export)
zen_weave_abi :: proc "c" () -> ^loom.Weave_Abi {
	return loom.export_weave(s.Made,
		accepts = {loom.accept(s.Bump, on_bump)},
		emits = {s.Sum},
		provides = {loom.provide(add)},
		made_with = loom.made_with(s.Setup, make_from),
		policy = {max_reloads = 2, revive_from_last_good = false},
		requests = {network = true, roles = {"storage"}})
}
