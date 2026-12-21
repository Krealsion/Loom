// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

package loom

// A weave written in Odin: its state is a struct, the shapes it accepts each have a handler, and
// `export_weave` makes the descriptor a host loads through the one exported symbol:
//
//     Ping  :: struct { seq: i64 }
//     Pong  :: struct { seq: i64 }
//     Count :: struct { handled: i64 }
//
//     on_ping :: proc(count: ^Count, ping: Ping, mail: ^loom.Mail) {
//         count.handled += 1
//         loom.reply(mail, Pong{seq = ping.seq})
//     }
//
//     @(export)
//     zen_weave_abi :: proc "c" () -> ^loom.Weave_Abi {
//         return loom.export_weave(Count, accepts = {loom.accept(Ping, on_ping)}, emits = {Pong})
//     }
//
// One weave a library. Each slot of the descriptor does what Loom's C++ export layer does for a
// C++ weave: bytes are parsed and admitted through the C door against the weave's own shapes
// before any handler sees them, and every outcome is a status. A slot never panics on what
// crosses the seam; a handler that panics ends the process, since Odin has nothing to unwind.

import "base:runtime"
import "core:c"
import "core:mem"
import "core:strings"
import "core:sync"

// One accepted shape and its handler, which receives the weave's state, the message and the
// delivery. The message's strings and lists live for the delivery: clone what the state keeps.
Accepted :: struct {
	shape:   typeid,
	state:   typeid,
	handler: rawptr,
	call:    proc(handler: rawptr, state: rawptr, message: rawptr, mail: ^Mail),
}

accept :: proc "contextless" ($M: typeid, handler: proc(state: ^$S, message: M, mail: ^Mail)) -> Accepted {
	call :: proc(handler: rawptr, state: rawptr, message: rawptr, mail: ^Mail) {
		(proc(^S, M, ^Mail))(handler)((^S)(state), (^M)(message)^, mail)
	}
	return Accepted{shape = M, state = S, handler = rawptr(handler), call = call}
}

// One function the weave provides, of its argument alone: it is handed nothing of an instance,
// and sends and reads nothing (MSG-14). A non-empty `failure` is the function failed, in words.
Provided :: struct {
	input:    typeid,
	output:   typeid,
	function: rawptr,
	call:     proc(function: rawptr, input: rawptr, output: rawptr) -> (failure: string),
}

@(private)
provide_answer :: proc "contextless" (function: proc(input: $In) -> $Out) -> Provided {
	call :: proc(function: rawptr, input: rawptr, output: rawptr) -> string {
		(^Out)(output)^ = (proc(In) -> Out)(function)((^In)(input)^)
		return ""
	}
	return Provided{input = In, output = Out, function = rawptr(function), call = call}
}

@(private)
provide_or_fail :: proc "contextless" (function: proc(input: $In) -> ($Out, string)) -> Provided {
	call :: proc(function: rawptr, input: rawptr, output: rawptr) -> string {
		out, failure := (proc(In) -> (Out, string))(function)((^In)(input)^)
		(^Out)(output)^ = out
		return failure
	}
	return Provided{input = In, output = Out, function = rawptr(function), call = call}
}

// A provided function, named by its input shape: `proc(In) -> Out`, or `proc(In) -> (Out,
// string)` for one that can fail.
provide :: proc {
	provide_answer,
	provide_or_fail,
}

// The value a weave is made with, and how the state is made from it: a non-empty `refusal` refuses
// the making, and those words are the load's.
Made_With :: struct {
	shape:   typeid,
	state:   typeid,
	handler: rawptr,
	call:    proc(handler: rawptr, state: rawptr, value: rawptr) -> (refusal: string),
}

made_with :: proc "contextless" ($M: typeid, make: proc(state: ^$S, value: M) -> (refusal: string)) -> Made_With {
	call :: proc(handler: rawptr, state: rawptr, value: rawptr) -> string {
		return (proc(^S, M) -> string)(handler)((^S)(state), (^M)(value)^)
	}
	return Made_With{shape = M, state = S, handler = rawptr(make), call = call}
}

// The weave's lifecycle policy, as Loom's `LifecyclePolicy` shape carries it.
Lifecycle_Policy :: struct {
	max_reloads:           i64,
	revive_from_last_good: bool,
}

DEFAULT_POLICY :: Lifecycle_Policy{max_reloads = 4, revive_from_last_good = true}

// What the weave asks of its host: advice, never authority, which the host decides alone.
Capability_Ask :: struct {
	network:    bool,
	filesystem: string,
	roles:      []string,
}

// The descriptor for a weave whose state is `S`. Called by the library's `zen_weave_abi`, which
// the host may call more than once: the first call's definition stands, and every call returns the
// same descriptor. `init` makes the state of a weave made from nothing, and may refuse; `release`
// frees what the state holds when it is replaced or destroyed.
export_weave :: proc "contextless" (
	$S: typeid,
	accepts: []Accepted,
	emits: []typeid = nil,
	provides: []Provided = nil,
	made_with: Made_With = {},
	init: proc(state: ^S) -> (refusal: string) = nil,
	release: proc(state: ^S) = nil,
	policy := DEFAULT_POLICY,
	requests: Capability_Ask = {},
) -> ^Weave_Abi {
	sync.guard(&weave_lock)
	if weave.exported {
		return &descriptor
	}
	context = runtime.default_context()
	context.allocator = runtime.heap_allocator()
	weave.state = S
	weave.accepts = clone_slice(accepts)
	weave.emits = clone_slice(emits)
	weave.provides = clone_slice(provides)
	weave.made = made_with
	weave.init = rawptr(init)
	weave.init_call = proc(f: rawptr, state: rawptr) -> string {
		return (proc(^S) -> string)(f)((^S)(state))
	}
	weave.release = rawptr(release)
	weave.release_call = proc(f: rawptr, state: rawptr) {
		(proc(^S))(f)((^S)(state))
	}
	weave.policy = policy
	weave.requests = Capability_Ask{requests.network, strings.clone(requests.filesystem), clone_strings(requests.roles)}
	descriptor = Weave_Abi{
		abi_version       = ABI_VERSION,
		size              = size_of(Weave_Abi),
		host_size         = size_of(Host_Api),
		manifest_version  = loom_manifest_version(),
		create            = slot_create,
		destroy           = slot_destroy,
		describe          = slot_describe,
		snapshot          = slot_snapshot,
		policy            = slot_policy,
		revive            = slot_revive,
		handle            = slot_handle,
		describe_creation = slot_describe_creation,
		create_with       = slot_create_with,
		provide           = slot_provide,
	}
	weave.exported = true
	return &descriptor
}

// ---- the one weave of this image ---------------------------------------------------------------

@(private)
Weave_Definition :: struct {
	exported:     bool,
	state:        typeid,
	accepts:      []Accepted,
	emits:        []typeid,
	provides:     []Provided,
	made:         Made_With,
	init:         rawptr,
	init_call:    proc(f: rawptr, state: rawptr) -> string,
	release:      rawptr,
	release_call: proc(f: rawptr, state: rawptr),
	policy:       Lifecycle_Policy,
	requests:     Capability_Ask,

	// Made once, the first time a slot needs them; `ready` says whether they were, and `why` why not.
	derived:       bool,
	ready:         bool,
	why:           string,
	state_shape:   ^Shape,
	doors:         []^Shape, // the accepted shapes, in order, the self-description door last
	handlers:      []int,    // each door's index in `accepts`; -1 for the self-description door
	emitted:       []^Shape,
	inputs:        []^Shape,
	outputs:       []^Shape,
	made_shape:    ^Shape,
	own:           ^Door_Registry, // every shape the weave declares, what an `any` is read against
}

@(private)
weave_lock: sync.Mutex
@(private)
weave: Weave_Definition
@(private)
descriptor: Weave_Abi

@(private)
Instance :: struct {
	state: rawptr,
}

// How deep this thread is in this image's slots: the temp allocator is freed when the outermost
// returns, since a call made from a handler can come back into this image's `provide`.
@(private, thread_local)
slot_depth: int

@(private)
enter :: proc "contextless" () -> runtime.Context {
	context = runtime.default_context()
	ctx := context
	ctx.allocator = runtime.heap_allocator()
	slot_depth += 1
	return ctx
}

@(private)
leave :: proc() {
	slot_depth -= 1
	if slot_depth == 0 {
		free_all(context.temp_allocator)
	}
}

// Make every shape the weave declares, once; false with `weave.why` when one is no shape.
@(private)
derive :: proc() -> bool {
	sync.guard(&weave_lock)
	if weave.derived {
		return weave.ready
	}
	weave.derived = true
	why: string
	weave.ready, why = derive_all()
	if !weave.ready {
		weave.why = strings.clone(why)
	}
	return weave.ready
}

@(private)
derive_all :: proc() -> (bool, string) {
	why: string
	if weave.state_shape, why = shape_of(weave.state); weave.state_shape == nil {
		return false, why
	}
	if weave.state_shape.form != .Record {
		return false, words("the state %v is a union or an enumeration, and a state is a record", weave.state)
	}
	describe_door, _ := shape_of(Describe_Accepted)
	doors := make([dynamic]^Shape)
	handlers := make([dynamic]int)
	for a, i in weave.accepts {
		if a.state != weave.state {
			return false, words("the handler for %v takes a %v as its state, and the weave's state is %v", a.shape, a.state, weave.state)
		}
		s: ^Shape
		if s, why = shape_of(a.shape); s == nil {
			return false, why
		}
		if s == describe_door {
			return false, "zen.DescribeAccepted is answered by this package from the accept-set; do not accept it"
		}
		append(&doors, s)
		append(&handlers, i)
	}
	append(&doors, describe_door)
	append(&handlers, -1)
	weave.doors = doors[:]
	weave.handlers = handlers[:]
	emitted := make([dynamic]^Shape)
	for e in weave.emits {
		s: ^Shape
		if s, why = shape_of(e); s == nil {
			return false, why
		}
		append(&emitted, s)
	}
	weave.emitted = emitted[:]
	inputs := make([dynamic]^Shape)
	outputs := make([dynamic]^Shape)
	for p in weave.provides {
		i, o: ^Shape
		if i, why = shape_of(p.input); i == nil {
			return false, why
		}
		if o, why = shape_of(p.output); o == nil {
			return false, why
		}
		append(&inputs, i)
		append(&outputs, o)
	}
	weave.inputs = inputs[:]
	weave.outputs = outputs[:]
	if weave.made.shape != nil {
		if weave.made.state != weave.state {
			return false, words("made_with makes a %v, and the weave's state is %v", weave.made.state, weave.state)
		}
		if weave.made_shape, why = shape_of(weave.made.shape); weave.made_shape == nil {
			return false, why
		}
	}
	// What an `any` the weave receives is read against: its doors, its state and what it emits,
	// and every shape they nest, as Loom's C++ export layer reads one.
	if loom_registry_new(&weave.own) != DOOR_OK {
		return false, "no memory for the weave's own shapes"
	}
	for s in weave.doors {
		register_closure(weave.own, type_info_of(s.id))
	}
	register_closure(weave.own, type_info_of(weave.state))
	for s in weave.emitted {
		register_closure(weave.own, type_info_of(s.id))
	}
	return true, ""
}

@(private)
register_closure :: proc(registry: ^Door_Registry, ti: ^runtime.Type_Info) {
	if named, ok := ti.variant.(^runtime.Type_Info_Named); ok {
		if s, _ := shape_of(ti.id); s != nil {
			loom_registry_add(registry, s.schema, NO_SINK)
			for f in s.fields {
				if !f.bare && f.type != nil {
					register_closure(registry, f.type)
				}
			}
			return
		}
		register_closure(registry, named.base)
		return
	}
	#partial switch v in ti.variant {
	case ^runtime.Type_Info_Slice:
		register_closure(registry, v.elem)
	case ^runtime.Type_Info_Dynamic_Array:
		register_closure(registry, v.elem)
	}
}

// ---- the slots ------------------------------------------------------------------------------------

@(private)
say :: proc "contextless" (sink: Byte_Sink, text: string) {
	if sink.write != nil && len(text) > 0 {
		sink.write(sink.ctx, raw_data(text), c.size_t(len(text)))
	}
}

@(private)
new_state :: proc() -> rawptr {
	ti := type_info_of(weave.state)
	memory, err := mem.alloc(ti.size, ti.align)
	return err == nil ? memory : nil
}

@(private)
drop_state :: proc(state: rawptr) {
	if state == nil {
		return
	}
	if weave.release != nil {
		weave.release_call(weave.release, state)
	}
	mem.free(state)
}

@(private)
slot_create :: proc "c" (refusal: Byte_Sink) -> rawptr {
	context = enter()
	defer leave()
	if !derive() {
		say(refusal, weave.why)
		return nil
	}
	if weave.made.shape != nil {
		// A weave made with a value is never made from nothing: the host gates a load's value
		// against its declared shape and calls `create_with`.
		say(refusal, "this weave is made with a value, and none was given")
		return nil
	}
	state := new_state()
	if state == nil {
		return nil
	}
	if weave.init != nil {
		if why := weave.init_call(weave.init, state); why != "" {
			say(refusal, why)
			drop_state(state)
			return nil
		}
	}
	instance := new(Instance)
	instance.state = state
	return instance
}

@(private)
slot_destroy :: proc "c" (instance: rawptr) {
	context = enter()
	defer leave()
	if instance == nil {
		return
	}
	drop_state((^Instance)(instance).state)
	free((^Instance)(instance))
}

// Serialize `v`, which this takes, to `sink`.
@(private)
write_value :: proc(v: ^Door_Value, sink: Byte_Sink) -> Zen_Status {
	defer loom_value_free(v)
	return loom_serialize(v, sink, NO_SINK) == DOOR_OK ? ZEN_OK : ZEN_ERR
}

@(private)
schemas_of :: proc(shapes: []^Shape) -> []^Door_Schema {
	out := make([]^Door_Schema, len(shapes), context.temp_allocator)
	for s, i in shapes {
		out[i] = s.schema
	}
	return out
}

@(private)
slot_describe :: proc "c" (instance: rawptr, sink: Byte_Sink) -> Zen_Status {
	context = enter()
	defer leave()
	if !derive() {
		return ZEN_ERR
	}
	ask: ^Door_Value
	r := weave.requests
	if r.network || r.filesystem != "" || len(r.roles) != 0 {
		ask = ask_value(r)
		if ask == nil {
			return ZEN_ERR
		}
	}
	defer if ask != nil {
		loom_value_free(ask)
	}
	doors := schemas_of(weave.doors)
	emitted := schemas_of(weave.emitted)
	inputs := schemas_of(weave.inputs)
	outputs := schemas_of(weave.outputs)
	m: ^Door_Value
	if loom_manifest_make(raw_data(doors), c.size_t(len(doors)), weave.state_shape.schema, ask, raw_data(emitted), c.size_t(len(emitted)), raw_data(inputs), raw_data(outputs), c.size_t(len(inputs)), loom_manifest_version(), &m, NO_SINK) != DOOR_OK {
		return ZEN_ERR
	}
	return write_value(m, sink)
}

@(private)
ask_value :: proc(r: Capability_Ask) -> ^Door_Value {
	name := "zen.CapabilityAsk"
	shape: ^Door_Schema
	if loom_known_schema(raw_data(name), c.size_t(len(name)), 1, &shape) != DOOR_OK {
		return nil
	}
	defer loom_schema_free(shape)
	v: ^Door_Value
	if loom_value_new(shape, &v) != DOOR_OK {
		return nil
	}
	roles: ^Door_List
	ok := loom_value_set_bool(v, 0, r.network ? 1 : 0) == DOOR_OK
	ok = ok && loom_value_set_text(v, 1, raw_data(r.filesystem), c.size_t(len(r.filesystem))) == DOOR_OK
	ok = ok && loom_list_new(&roles) == DOOR_OK
	for role in r.roles {
		ok = ok && loom_list_add_text(roles, raw_data(role), c.size_t(len(role))) == DOOR_OK
	}
	ok = ok && loom_value_set_list(v, 2, roles) == DOOR_OK
	if !ok {
		loom_value_free(v)
		return nil
	}
	return v
}

@(private)
slot_snapshot :: proc "c" (instance: rawptr, sink: Byte_Sink) -> Zen_Status {
	context = enter()
	defer leave()
	if instance == nil || !derive() {
		return ZEN_ERR
	}
	v, st := encode(weave.state_shape, (^Instance)(instance).state)
	if st != DOOR_OK {
		return ZEN_ERR
	}
	return write_value(v, sink)
}

@(private)
slot_policy :: proc "c" (instance: rawptr, sink: Byte_Sink) -> Zen_Status {
	context = enter()
	defer leave()
	name := "LifecyclePolicy"
	shape: ^Door_Schema
	if loom_known_schema(raw_data(name), c.size_t(len(name)), 1, &shape) != DOOR_OK {
		return ZEN_ERR
	}
	defer loom_schema_free(shape)
	v: ^Door_Value
	if loom_value_new(shape, &v) != DOOR_OK {
		return ZEN_ERR
	}
	if loom_value_set_int(v, 0, weave.policy.max_reloads) != DOOR_OK ||
	   loom_value_set_bool(v, 1, weave.policy.revive_from_last_good ? 1 : 0) != DOOR_OK {
		loom_value_free(v)
		return ZEN_ERR
	}
	return write_value(v, sink)
}

// Parse `bytes` and admit them at `door`, against `open` for an `any`: the value, or why not.
@(private)
admit_bytes :: proc(bytes: [^]u8, n: c.size_t, door: ^Door_Schema, open: ^Door_Registry, words_out: ^Bytes_Out = nil) -> (^Door_Value, Door_Status) {
	claim: ^Door_Unverified
	if st := loom_parse(bytes, n, &claim); st != DOOR_OK {
		return nil, st
	}
	defer loom_unverified_free(claim)
	v: ^Door_Value
	st := loom_admit(claim, door, open, &v, words_out != nil ? sink_into(words_out) : NO_SINK)
	return v, st
}

// The shape among `shapes` the bytes claim to be, by name and version, and the claim's name.
@(private)
claimed_among :: proc(bytes: [^]u8, n: c.size_t, shapes: []^Shape) -> (index: int, claimed: string) {
	claim: ^Door_Unverified
	if loom_parse(bytes, n, &claim) != DOOR_OK {
		return -1, ""
	}
	defer loom_unverified_free(claim)
	name: [^]u8
	name_len: c.size_t
	version: u32
	loom_unverified_claim(claim, &name, &name_len, &version)
	claimed = strings.clone(string(name[:name_len]), context.temp_allocator)
	for s, i in shapes {
		if s.name == claimed && s.version == version {
			return i, claimed
		}
	}
	return -1, claimed
}

@(private)
slot_revive :: proc "c" (instance: rawptr, state: [^]u8, n: c.size_t) -> Zen_Status {
	context = enter()
	defer leave()
	if instance == nil || !derive() {
		return ZEN_ERR
	}
	// The host admitted these bytes; they are admitted again against this image's own state shape.
	v, st := admit_bytes(state, n, weave.state_shape.schema, weave.own)
	if st != DOOR_OK {
		return ZEN_ERR_REFUSED
	}
	defer loom_value_free(v)
	fresh := new_state()
	if fresh == nil {
		return ZEN_ERR
	}
	if !decode(weave.state_shape, v, fresh, context.allocator) {
		mem.free(fresh)
		return ZEN_ERR_REFUSED
	}
	inst := (^Instance)(instance)
	// What the instance keeps apart from its state stays the instance's across a revive.
	for k in weave.state_shape.kept_apart {
		mem.copy(rawptr(uintptr(fresh) + k[0]), rawptr(uintptr(inst.state) + k[0]), int(k[1]))
		mem.zero(rawptr(uintptr(inst.state) + k[0]), int(k[1]))
	}
	drop_state(inst.state)
	inst.state = fresh
	return ZEN_OK
}

@(private)
slot_handle :: proc "c" (instance: rawptr, delivery: ^Delivery, payload: [^]u8, n: c.size_t, host: ^Host_Api) -> Zen_Status {
	context = enter()
	defer leave()
	if instance == nil || !derive() {
		return ZEN_ERR
	}
	at, _ := claimed_among(payload, n, weave.doors)
	if at < 0 {
		return ZEN_ERR_UNKNOWN_SCHEMA
	}
	door := weave.doors[at]
	v, st := admit_bytes(payload, n, door.schema, weave.own)
	if st != DOOR_OK {
		return ZEN_ERR_REFUSED
	}
	defer loom_value_free(v)
	mail := mail_of(delivery, host)
	handler := weave.handlers[at]
	if handler < 0 {
		answer_described(&mail)
		return ZEN_OK
	}
	ti := type_info_of(door.id)
	message, err := mem.alloc(ti.size, ti.align, context.temp_allocator)
	if err != nil || !decode(door, v, message, context.temp_allocator) {
		return ZEN_ERR_REFUSED
	}
	a := weave.accepts[handler]
	a.call(a.handler, (^Instance)(instance).state, message, &mail)
	return ZEN_OK
}

// Answer zen.DescribeAccepted from the accept-set, the same vector the host matched the delivery
// against: an answer to the asker, ordinary speech to a reply address elsewhere, none to a root.
@(private)
answer_described :: proc(mail: ^Mail) {
	doors := schemas_of(weave.doors)
	v: ^Door_Value
	if loom_accepted_shapes_make(raw_data(doors), c.size_t(len(doors)), &v) != DOOR_OK {
		return
	}
	bytes, ok := serialized(v)
	if !ok {
		return
	}
	to := mail.reply_to != 0 ? mail.reply_to : mail.sender
	if to == 0 {
		return
	}
	if to == mail.sender {
		if host_has(mail.host, offset_of(Host_Api, answer), rawptr(mail.host.answer)) {
			mail.host.answer(mail.host.ctx, raw_data(bytes), c.size_t(len(bytes)))
		}
		return
	}
	if host_has(mail.host, offset_of(Host_Api, send), rawptr(mail.host.send)) {
		attempt: u64
		mail.host.send(mail.host.ctx, u64(to), 0, mail.correlation, raw_data(bytes), c.size_t(len(bytes)), &attempt)
	}
}

@(private)
slot_describe_creation :: proc "c" (sink: Byte_Sink) -> Zen_Status {
	context = enter()
	defer leave()
	if !derive() {
		return ZEN_ERR
	}
	if weave.made_shape == nil {
		return ZEN_OK
	}
	v: ^Door_Value
	if loom_creation_make(weave.made_shape.schema, &v) != DOOR_OK {
		return ZEN_ERR
	}
	return write_value(v, sink)
}

@(private)
slot_create_with :: proc "c" (refusal: Byte_Sink, value: [^]u8, n: c.size_t) -> rawptr {
	context = enter()
	defer leave()
	if !derive() {
		say(refusal, weave.why)
		return nil
	}
	if weave.made_shape == nil {
		say(refusal, "this weave is made with no value, and one was given")
		return nil
	}
	gate_words := Bytes_Out{data = make([dynamic]u8, context.temp_allocator)}
	v, st := admit_bytes(value, n, weave.made_shape.schema, nil, &gate_words)
	if st != DOOR_OK {
		say(refusal, strings.concatenate({"the creation value is refused by this weave's gate: ", string(gate_words.data[:])}, context.temp_allocator))
		return nil
	}
	defer loom_value_free(v)
	ti := type_info_of(weave.made_shape.id)
	made, err := mem.alloc(ti.size, ti.align, context.temp_allocator)
	if err != nil || !decode(weave.made_shape, v, made, context.temp_allocator) {
		return nil
	}
	state := new_state()
	if state == nil {
		return nil
	}
	if why := weave.made.call(weave.made.handler, state, made); why != "" {
		say(refusal, why)
		drop_state(state)
		return nil
	}
	instance := new(Instance)
	instance.state = state
	return instance
}

@(private)
slot_provide :: proc "c" (argument: [^]u8, n: c.size_t, answer: Byte_Sink, words_sink: Byte_Sink) -> Zen_Status {
	context = enter()
	defer leave()
	if !derive() {
		say(words_sink, weave.why)
		return ZEN_ERR
	}
	at, claimed := claimed_among(argument, n, weave.inputs)
	if at < 0 {
		say(words_sink, strings.concatenate({"this image provides no function from ", claimed}, context.temp_allocator))
		return ZEN_ERR_UNKNOWN_SCHEMA
	}
	gate_words := Bytes_Out{data = make([dynamic]u8, context.temp_allocator)}
	v, st := admit_bytes(argument, n, weave.inputs[at].schema, nil, &gate_words)
	if st != DOOR_OK {
		say(words_sink, strings.concatenate({"the argument is refused by this image's gate: ", string(gate_words.data[:])}, context.temp_allocator))
		return ZEN_ERR_REFUSED
	}
	defer loom_value_free(v)
	in_info := type_info_of(weave.inputs[at].id)
	out_info := type_info_of(weave.outputs[at].id)
	input, e1 := mem.alloc(in_info.size, in_info.align, context.temp_allocator)
	output, e2 := mem.alloc(out_info.size, out_info.align, context.temp_allocator)
	if e1 != nil || e2 != nil || !decode(weave.inputs[at], v, input, context.temp_allocator) {
		return ZEN_ERR
	}
	p := weave.provides[at]
	if failure := p.call(p.function, input, output); failure != "" {
		say(words_sink, failure)
		return ZEN_ERR
	}
	out, est := encode(weave.outputs[at], output)
	if est != DOOR_OK {
		say(words_sink, "the function's answer is not its output shape")
		return ZEN_ERR
	}
	return write_value(out, answer)
}

@(private)
clone_slice :: proc(s: []$T) -> []T {
	if len(s) == 0 {
		return nil
	}
	out := make([]T, len(s))
	copy(out, s)
	return out
}

@(private)
clone_strings :: proc(s: []string) -> []string {
	out := clone_slice(s)
	for &x in out {
		x = strings.clone(x)
	}
	return out
}
