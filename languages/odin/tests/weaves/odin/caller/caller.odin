// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Calls the function the role a Go names provides, Add to Sum, and keeps each answer or refusal.
package caller

import loom "../../../../loom"
import s "../shapes"

on_go :: proc(c: ^s.Calls, go: s.Go, mail: ^loom.Mail) {
	sum, refusal, _ := loom.call(mail, go.role, s.Add{a = go.seq, b = 1}, s.Sum)
	append(&c.answers, sum.value)
	append(&c.refusals, i64(refusal))
}

@(export)
zen_weave_abi :: proc "c" () -> ^loom.Weave_Abi {
	return loom.export_weave(s.Calls, accepts = {loom.accept(s.Go, on_go)})
}
