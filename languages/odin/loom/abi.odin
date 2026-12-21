// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

package loom

// The Zen Weave C ABI, `zen/kernel/abi.h`, as Odin lays it out: the descriptor a weave's library
// exports, the facts of one delivery, and the host's table of doors. Field for field and slot
// for slot the header's, in its order, so a host reads an Odin weave as it reads any other. The
// header's comments are the contract; what is said here is only what Odin adds.

import "core:c"

// The ABI this package is built against, and the oldest a host it runs in may be.
ABI_VERSION :: 17
ABI_OLDEST :: 13

Zen_Status :: distinct i32

ZEN_OK :: Zen_Status(0)
ZEN_ERR :: Zen_Status(-1)
ZEN_ERR_REFUSED :: Zen_Status(-2)
ZEN_ERR_UNKNOWN_SCHEMA :: Zen_Status(-3)
ZEN_ERR_NO_TARGET :: Zen_Status(-4)
ZEN_ERR_ROLE_AUTHORSHIP_DENIED :: Zen_Status(-5)
ZEN_ERR_PENDING_PER_SENDER :: Zen_Status(-10)
ZEN_ERR_ASK_ENDED_NOT_ACCEPTED :: Zen_Status(-11)
ZEN_ERR_CALL_BASE :: Zen_Status(-200)

// Delivery provenance, one value a delivery (ZEN_PROV_*).
Provenance :: enum u32 {
	None              = 0,
	Answer            = 1,
	Activation        = 2,
	Dispatch_Refusal  = 3,
	Ask_Ended         = 4,
}

ZEN_TURN_KNOWN :: 1

Byte_Sink :: struct {
	ctx:   rawptr,
	write: proc "c" (ctx: rawptr, data: [^]u8, len: c.size_t),
}

// Senses' authorship record. This package claims and reads nothing, so it is here only to keep
// the host table's layout.
Sense_By :: struct {
	size:                          u32,
	author_life_is_current:        u32,
	author_incarnation_is_current: u32,
	role_holder_is_current:        u32,
	author:                        u64,
	author_life:                   u64,
	author_incarnation:            u64,
	revision:                      u64,
}

Delivery :: struct {
	size:              u32,
	provenance:        u32,
	sender:            u64,
	reply_to:          u64,
	correlation:       u64,
	attested_sequence: i64,
	authored_role:     cstring,
	addressed_role:    cstring,
	turn:              u32,
	turn_ms:           i64,
	turn_date_ms:      i64,
}

Host_Api :: struct {
	size:               u32,
	ctx:                rawptr,
	send:               proc "c" (ctx: rawptr, target, reply_to, correlation: u64, payload: [^]u8, len: c.size_t, attempt_out: ^u64) -> Zen_Status,
	publish:            proc "c" (ctx: rawptr, reply_to, correlation: u64, payload: [^]u8, len: c.size_t) -> Zen_Status,
	send_to_role:       proc "c" (ctx: rawptr, role: cstring, reply_to, correlation: u64, payload: [^]u8, len: c.size_t, attempt_out: ^u64) -> Zen_Status,
	defer_answer:       proc "c" (ctx: rawptr) -> u64,
	answer_deferred:    proc "c" (ctx: rawptr, token: u64, payload: [^]u8, len: c.size_t) -> Zen_Status,
	release_deferred:   proc "c" (ctx: rawptr, token: u64),
	answer:             proc "c" (ctx: rawptr, payload: [^]u8, len: c.size_t) -> Zen_Status,
	role_send:          proc "c" (ctx: rawptr, as_role: cstring, target, reply_to, correlation: u64, payload: [^]u8, len: c.size_t, attempt_out: ^u64) -> Zen_Status,
	role_send_to_role:  proc "c" (ctx: rawptr, as_role, to_role: cstring, reply_to, correlation: u64, payload: [^]u8, len: c.size_t, attempt_out: ^u64) -> Zen_Status,
	role_publish:       proc "c" (ctx: rawptr, as_role: cstring, reply_to, correlation: u64, payload: [^]u8, len: c.size_t, recipients_out: ^u64) -> Zen_Status,
	// The four Senses doors and the joint offer: never called by this package.
	sense_claim:        rawptr,
	sense_role_claim:   rawptr,
	sense_observe:      rawptr,
	sense_observe_role: rawptr,
	sense_offer:        rawptr,
	ask:                proc "c" (ctx: rawptr, as_role: cstring, target: u64, to_role: cstring, reply_to, correlation: u64, payload: [^]u8, len: c.size_t, attempt_out: ^u64) -> Zen_Status,
	call:               proc "c" (ctx: rawptr, role: cstring, argument: [^]u8, len: c.size_t, output_name: cstring, output_version: u32, answer: Byte_Sink, words: Byte_Sink) -> Zen_Status,
}

Weave_Abi :: struct {
	abi_version:       u32,
	size:              u32,
	host_size:         u32,
	manifest_version:  u32,
	create:            proc "c" (refusal: Byte_Sink) -> rawptr,
	destroy:           proc "c" (instance: rawptr),
	describe:          proc "c" (instance: rawptr, sink: Byte_Sink) -> Zen_Status,
	snapshot:          proc "c" (instance: rawptr, sink: Byte_Sink) -> Zen_Status,
	policy:            proc "c" (instance: rawptr, sink: Byte_Sink) -> Zen_Status,
	revive:            proc "c" (instance: rawptr, state: [^]u8, len: c.size_t) -> Zen_Status,
	handle:            proc "c" (instance: rawptr, delivery: ^Delivery, payload: [^]u8, len: c.size_t, host: ^Host_Api) -> Zen_Status,
	// A weave of this package claims nothing, so no joint operation publishes one of its claims:
	// the slot stays null, which a host reads as a weave shown nothing.
	claim_published:   rawptr,
	describe_creation: proc "c" (sink: Byte_Sink) -> Zen_Status,
	create_with:       proc "c" (refusal: Byte_Sink, value: [^]u8, len: c.size_t) -> rawptr,
	provide:           proc "c" (argument: [^]u8, len: c.size_t, answer: Byte_Sink, words: Byte_Sink) -> Zen_Status,
}

// Whether the host's table reaches the slot at `offset` whole, and fills it: a slot past the
// table's size is a door this host does not have, refused as a null one is (ZEN_ABI_REACHES).
@(private)
host_has :: #force_inline proc "contextless" (host: ^Host_Api, offset: uintptr, slot: rawptr) -> bool {
	return host != nil && uintptr(host.size) >= offset + size_of(rawptr) && slot != nil
}

// Whether the host's delivery reaches a fact ending at `end`: a fact past its size is absent.
@(private)
delivery_has :: #force_inline proc "contextless" (d: ^Delivery, end: uintptr) -> bool {
	return d != nil && uintptr(d.size) >= end
}
