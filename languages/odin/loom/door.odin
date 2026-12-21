// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

package loom

// Loom's C door, `zen/c/loom.h`, as Odin calls it. Every value this package builds, reads,
// serializes, parses or admits goes through these functions, which are Loom's own code: the
// package holds no wire format, no schema identity and no gate of its own. The declarations
// follow the header one for one; its comments are the contract.

import "base:runtime"
import "core:c"

when ODIN_OS == .Windows {
	foreign import loom_c "system:loom-c.lib"
} else {
	foreign import loom_c "system:loom-c"
}

// The door's version this package is written against: a library older than it is refused.
DOOR_VERSION :: 1

Door_Status :: distinct i32

DOOR_OK :: Door_Status(0)
DOOR_ERR_ABSENT :: Door_Status(-3)
DOOR_ERR_UNKNOWN :: Door_Status(-9)
DOOR_REFUSED_BASE :: Door_Status(-100)
DOOR_REFUSED_UNKNOWN_SCHEMA :: Door_Status(-102)

Door_Kind :: enum u32 {
	Int     = 0,
	Float   = 1,
	Text    = 2,
	Bool    = 3,
	Bytes   = 4,
	Message = 5,
	List    = 6,
	Union   = 7,
	Any     = 8,
}

Door_Form :: enum u32 {
	Record = 0,
	Union  = 1,
}

// The door's handles, opaque here as there.
Door_Schema :: struct {}
Door_Value :: struct {}
Door_List :: struct {}
Door_Unverified :: struct {}
Door_Registry :: struct {}

Type_Token :: struct {
	kind:  Door_Kind,
	shape: ^Door_Schema,
}

Field_Spec :: struct {
	name:     [^]u8,
	name_len: c.size_t,
	type:     [^]Type_Token,
	type_len: c.size_t,
	required: u32,
	carries:  u32,
}

@(default_calling_convention = "c")
foreign loom_c {
	loom_c_version :: proc() -> u32 ---
	loom_status_name :: proc(status: Door_Status) -> cstring ---

	loom_schema_make :: proc(form: Door_Form, name: [^]u8, name_len: c.size_t, version: u32, fields: [^]Field_Spec, field_count: c.size_t, out: ^^Door_Schema, words: Byte_Sink) -> Door_Status ---
	loom_schema_free :: proc(schema: ^Door_Schema) ---
	loom_schema_content_id :: proc(schema: ^Door_Schema) -> u64 ---
	loom_schema_name :: proc(schema: ^Door_Schema, name: ^[^]u8, len: ^c.size_t) ---
	loom_schema_version :: proc(schema: ^Door_Schema) -> u32 ---
	loom_schema_same_identity :: proc(a, b: ^Door_Schema) -> u32 ---
	loom_known_schema :: proc(name: [^]u8, name_len: c.size_t, version: u32, out: ^^Door_Schema) -> Door_Status ---

	loom_registry_new :: proc(out: ^^Door_Registry) -> Door_Status ---
	loom_registry_free :: proc(registry: ^Door_Registry) ---
	loom_registry_add :: proc(registry: ^Door_Registry, schema: ^Door_Schema, words: Byte_Sink) -> Door_Status ---

	loom_value_new :: proc(schema: ^Door_Schema, out: ^^Door_Value) -> Door_Status ---
	loom_value_free :: proc(value: ^Door_Value) ---
	loom_value_schema :: proc(value: ^Door_Value) -> ^Door_Schema ---
	loom_value_set_int :: proc(value: ^Door_Value, index: c.size_t, v: i64) -> Door_Status ---
	loom_value_set_float :: proc(value: ^Door_Value, index: c.size_t, v: f64) -> Door_Status ---
	loom_value_set_bool :: proc(value: ^Door_Value, index: c.size_t, v: u32) -> Door_Status ---
	loom_value_set_text :: proc(value: ^Door_Value, index: c.size_t, text: [^]u8, len: c.size_t) -> Door_Status ---
	loom_value_set_bytes :: proc(value: ^Door_Value, index: c.size_t, data: [^]u8, len: c.size_t) -> Door_Status ---
	loom_value_set_value :: proc(value: ^Door_Value, index: c.size_t, nested: ^Door_Value) -> Door_Status ---
	loom_value_set_list :: proc(value: ^Door_Value, index: c.size_t, list: ^Door_List) -> Door_Status ---
	loom_value_choose :: proc(value: ^Door_Value, index: c.size_t) -> Door_Status ---
	loom_value_has :: proc(value: ^Door_Value, index: c.size_t) -> u32 ---
	loom_value_chosen :: proc(value: ^Door_Value, index: ^c.size_t) -> Door_Status ---
	loom_value_int :: proc(value: ^Door_Value, index: c.size_t, out: ^i64) -> Door_Status ---
	loom_value_float :: proc(value: ^Door_Value, index: c.size_t, out: ^f64) -> Door_Status ---
	loom_value_bool :: proc(value: ^Door_Value, index: c.size_t, out: ^u32) -> Door_Status ---
	loom_value_text :: proc(value: ^Door_Value, index: c.size_t, text: ^[^]u8, len: ^c.size_t) -> Door_Status ---
	loom_value_bytes :: proc(value: ^Door_Value, index: c.size_t, data: ^[^]u8, len: ^c.size_t) -> Door_Status ---
	loom_value_value :: proc(value: ^Door_Value, index: c.size_t, nested: ^^Door_Value) -> Door_Status ---
	loom_value_list :: proc(value: ^Door_Value, index: c.size_t, list: ^^Door_List) -> Door_Status ---

	loom_list_new :: proc(out: ^^Door_List) -> Door_Status ---
	loom_list_free :: proc(list: ^Door_List) ---
	loom_list_add_int :: proc(list: ^Door_List, v: i64) -> Door_Status ---
	loom_list_add_float :: proc(list: ^Door_List, v: f64) -> Door_Status ---
	loom_list_add_bool :: proc(list: ^Door_List, v: u32) -> Door_Status ---
	loom_list_add_text :: proc(list: ^Door_List, text: [^]u8, len: c.size_t) -> Door_Status ---
	loom_list_add_bytes :: proc(list: ^Door_List, data: [^]u8, len: c.size_t) -> Door_Status ---
	loom_list_add_value :: proc(list: ^Door_List, nested: ^Door_Value) -> Door_Status ---
	loom_list_add_list :: proc(list: ^Door_List, inner: ^Door_List) -> Door_Status ---
	loom_list_len :: proc(list: ^Door_List) -> c.size_t ---
	loom_list_int :: proc(list: ^Door_List, at: c.size_t, out: ^i64) -> Door_Status ---
	loom_list_float :: proc(list: ^Door_List, at: c.size_t, out: ^f64) -> Door_Status ---
	loom_list_bool :: proc(list: ^Door_List, at: c.size_t, out: ^u32) -> Door_Status ---
	loom_list_text :: proc(list: ^Door_List, at: c.size_t, text: ^[^]u8, len: ^c.size_t) -> Door_Status ---
	loom_list_bytes :: proc(list: ^Door_List, at: c.size_t, data: ^[^]u8, len: ^c.size_t) -> Door_Status ---
	loom_list_value :: proc(list: ^Door_List, at: c.size_t, nested: ^^Door_Value) -> Door_Status ---
	loom_list_list :: proc(list: ^Door_List, at: c.size_t, inner: ^^Door_List) -> Door_Status ---

	loom_serialize :: proc(value: ^Door_Value, sink: Byte_Sink, words: Byte_Sink) -> Door_Status ---
	loom_serialize_json :: proc(value: ^Door_Value, sink: Byte_Sink, words: Byte_Sink) -> Door_Status ---
	loom_parse :: proc(bytes: [^]u8, len: c.size_t, out: ^^Door_Unverified) -> Door_Status ---
	loom_unverified_free :: proc(claim: ^Door_Unverified) ---
	loom_unverified_claim :: proc(claim: ^Door_Unverified, name: ^[^]u8, name_len: ^c.size_t, version: ^u32) ---
	loom_admit :: proc(claim: ^Door_Unverified, door: ^Door_Schema, open: ^Door_Registry, out: ^^Door_Value, words: Byte_Sink) -> Door_Status ---
	loom_admit_value :: proc(candidate: ^Door_Value, door: ^Door_Schema, open: ^Door_Registry, out: ^^Door_Value, words: Byte_Sink) -> Door_Status ---

	loom_manifest_version :: proc() -> u32 ---
	loom_manifest_make :: proc(accepted: [^]^Door_Schema, accepted_count: c.size_t, state: ^Door_Schema, requests: ^Door_Value, emitted: [^]^Door_Schema, emitted_count: c.size_t, provided_inputs: [^]^Door_Schema, provided_outputs: [^]^Door_Schema, provided_count: c.size_t, version: u32, out: ^^Door_Value, words: Byte_Sink) -> Door_Status ---
	loom_creation_make :: proc(shape: ^Door_Schema, out: ^^Door_Value) -> Door_Status ---
	loom_accepted_shapes_make :: proc(accepted: [^]^Door_Schema, count: c.size_t, out: ^^Door_Value) -> Door_Status ---
}

NO_SINK :: Byte_Sink{}

// Bytes collected from the door or a host, and whether all of them were held: a sink is called
// from frames no panic may cross, so a write that could not be held is recorded instead. The
// array keeps the allocator it was made with.
Bytes_Out :: struct {
	data: [dynamic]u8,
	lost: bool,
}

// A sink appending to `out`, whose bytes the caller frees. What is written is copied at once, as a
// sink's contract says.
sink_into :: proc "contextless" (out: ^Bytes_Out) -> Byte_Sink {
	return Byte_Sink{ctx = out, write = bytes_out_write}
}

@(private)
bytes_out_write :: proc "c" (ctx: rawptr, data: [^]u8, n: c.size_t) {
	context = runtime.default_context()
	out := (^Bytes_Out)(ctx)
	if n == 0 || out.lost {
		return
	}
	at := len(out.data)
	if err := resize(&out.data, at + int(n)); err != nil {
		out.lost = true
		return
	}
	copy(out.data[at:], data[:n])
}
