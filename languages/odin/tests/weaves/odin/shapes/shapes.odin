// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The shapes the witnesses' Odin weaves speak, each the twin of tests/weaves/cpp/shapes.hpp's:
// the same name, version and fields, so the same content id.
package shapes

import loom "../../../../loom"

Ping :: struct { seq: i64 }
Pong :: struct { seq: i64 }
Go :: struct { role: string, seq: i64, as_role: string }
Try :: struct { act: i64, target: i64 }
Bump :: struct { by: i64 }
Add :: struct { a: i64, b: i64 }
Sum :: struct { value: i64 }
Setup :: struct { start: i64, label: string }

Mark :: struct { at: i64, tags: []string }
Moved :: struct { dx: f64 }
Stopped :: distinct loom.Nothing
Step :: union { Moved, Stopped }
Color :: enum { red, green, blue }

// The states.
Count :: struct { handled: i64, authored: string, addressed: string, turn_known: bool }
Heard :: struct { asked: i64, refused: i64, answered: i64, unsolicited: i64, ended: i64 }
Outcomes :: struct { acts: [dynamic]i64, queued: [dynamic]i64, refusals: [dynamic]i64 }
Made :: struct { count: i64, label: string, note: Maybe(string), marks: []Mark, step: Step, color: Color, raw: []u8 }
Calls :: struct { answers: [dynamic]i64, refusals: [dynamic]i64 }
