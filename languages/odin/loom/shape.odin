// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

package loom

// Shapes from Odin types. A named struct is a record shape, a named union a union shape, a named
// enum an enumeration: each is named by its type's name at version 1 unless `declare` says
// otherwise, and its fields are the struct's in declared order, so an Odin `Ping` and a C++
// `Ping` with the same fields are one shape, with one content id. The schema is made by the C
// door, which is the core's SchemaBuilder: the content id is Loom's, not this file's.
//
// A field's type is its kind:
//
//     i64, int                Int        string        Text
//     f64                     Float      bool          Bool
//     []u8, [dynamic]u8       Bytes      any           Any (a value of any shape this weave knows)
//     []T, [dynamic]T         List of T  Maybe(T)      an optional field of T, absent when nil
//     a named struct, union or enum: that shape, nested
//
// A field tagged `loom:"-"` is no part of the shape: the instance keeps it, and no snapshot
// carries it.
//
// A union's case is named by its variant's shape name, or by the names `declare` gives it in
// order; a variant that is a distinct `Nothing` carries nothing, and is named by its type. Any
// other type has no Loom kind, and a shape that holds one is refused with words saying which.
//
// Values cross as the door's values: `encode` builds one from an Odin value and `decode` writes
// an admitted one into Odin memory, with the allocator it is handed. Nothing here judges a value:
// the gate does, in the door.

import "base:runtime"
import "core:c"
import "core:fmt"
import "core:mem"
import "core:strings"
import "core:sync"

// A union variant that carries nothing: `Stopped :: distinct loom.Nothing`. A case of a union,
// never a field.
Nothing :: struct {
	carries_nothing: [0]u8,
}

Shape_Form :: enum u8 {
	Record,
	Union,
	Enumeration,
}

// One Odin type that is a shape, as this package knows it for the life of the image.
Shape :: struct {
	id:      typeid,
	name:    string,
	version: u32,
	form:    Shape_Form,
	schema:  ^Door_Schema,
	fields:  []Shape_Field,
	// A record's fields kept apart from the shape (`loom:"-"`), as offset and size.
	kept_apart: [][2]uintptr,
	// A union's tag: where it is and whether tag 0 is a case (`#no_nil`) or nil.
	tag_offset: uintptr,
	tag_size:   int,
	no_nil:     bool,
}

// A record's field, a union's case or an enumeration's member.
Shape_Field :: struct {
	name:     string,
	offset:   uintptr,
	// The type a field's datum has: a `Maybe(T)` field's `T`.
	type:     ^runtime.Type_Info,
	optional: bool,
	// A `Maybe(T)` field's own tag, after its datum.
	maybe_tag_offset: uintptr,
	maybe_tag_size:   int,
	bare:     bool,
	value:    i64,
}

// What `declare` says of a type before its shape is first made.
@(private)
Declared :: struct {
	name:    string,
	version: u32,
	cases:   []string,
}

@(private)
shapes_lock: sync.Mutex
@(private)
shapes_made: map[typeid]^Shape
@(private)
shapes_declared: map[typeid]Declared
@(private)
shapes_making: map[typeid]bool

// Say what a type's shape is named, its version, and for a union the names of its cases in order.
// Called before the shape is first used, from an `@(init)` procedure, which is "contextless": a shape once made never
// changes, so a later declaration that disagrees is refused when the shape is made.
declare :: proc "contextless" (T: typeid, name: string, version: u32 = 1, cases: []string = nil) {
	context = runtime.default_context()
	context.allocator = runtime.heap_allocator()
	sync.guard(&shapes_lock)
	shapes_declared[T] = Declared{strings.clone(name), version, clone_names(cases)}
}

@(private)
clone_names :: proc(names: []string) -> []string {
	if len(names) == 0 {
		return nil
	}
	out := make([]string, len(names))
	for n, i in names {
		out[i] = strings.clone(n)
	}
	return out
}

// The shape of `T`, made the first time it is asked for; nil, with the words saying why, for a
// type that is no shape.
shape_of :: proc(T: typeid) -> (^Shape, string) {
	sync.guard(&shapes_lock)
	return shape_locked(type_info_of(T))
}

@(private)
shape_locked :: proc(ti: ^runtime.Type_Info) -> (shape: ^Shape, why: string) {
	if s, ok := shapes_made[ti.id]; ok {
		return s, ""
	}
	named, is_named := ti.variant.(^runtime.Type_Info_Named)
	if !is_named {
		return nil, words("a shape is a named type, and %v is not one", ti.id)
	}
	if shapes_making[ti.id] {
		return nil, words("%v holds itself: a shape nests only shapes made before it", ti.id)
	}
	context.allocator = runtime.heap_allocator()
	shapes_making[ti.id] = true
	defer delete_key(&shapes_making, ti.id)

	s := new(Shape)
	s.id = ti.id
	s.name = named.name
	s.version = 1
	declared, has_declared := shapes_declared[ti.id]
	if has_declared {
		s.name = declared.name
		s.version = declared.version
	}
	ok: bool
	#partial switch base in named.base.variant {
	case ^runtime.Type_Info_Struct:
		s.form = .Record
		ok, why = record_fields(s, base)
	case ^runtime.Type_Info_Union:
		s.form = .Union
		ok, why = union_cases(s, base, declared.cases)
	case ^runtime.Type_Info_Enum:
		s.form = .Enumeration
		ok, why = enum_members(s, base)
	case:
		ok, why = false, words("%v is a %v, which is no record, union or enumeration", ti.id, named.base.id)
	}
	if ok {
		ok, why = make_schema(s)
	}
	if !ok {
		free_shape(s)
		return nil, why
	}
	// A shape Loom itself defines is this package's only as Loom defines it: the door holds the
	// definition, and an Odin type declared with its name must be the same shape.
	known: ^Door_Schema
	if loom_known_schema(raw_data(s.name), c.size_t(len(s.name)), s.version, &known) == DOOR_OK {
		same := loom_schema_same_identity(known, s.schema) == 1
		loom_schema_free(known)
		if !same {
			why = words("%v is declared as Loom's %v v%v, and its fields are not that shape's", ti.id, s.name, s.version)
			free_shape(s)
			return nil, why
		}
	}
	shapes_made[ti.id] = s
	return s, ""
}

@(private)
record_fields :: proc(s: ^Shape, st: ^runtime.Type_Info_Struct) -> (bool, string) {
	fields := make([dynamic]Shape_Field)
	kept := make([dynamic][2]uintptr)
	for i in 0 ..< int(st.field_count) {
		if is_kept_apart(st.tags[i]) {
			append(&kept, [2]uintptr{st.offsets[i], uintptr(st.types[i].size)})
			continue // the instance keeps it, and no snapshot carries it
		}
		f := Shape_Field{name = st.names[i], offset = st.offsets[i], type = st.types[i]}
		if is_nothing(f.type) {
			delete(fields)
			return false, words("%v.%v is a Nothing, which is a union's case, never a field", s.id, f.name)
		}
		if inner, tag_offset, tag_size, is_maybe := maybe_of(f.type); is_maybe {
			f.type = inner
			f.optional = true
			f.maybe_tag_offset = tag_offset
			f.maybe_tag_size = tag_size
		}
		append(&fields, f)
	}
	s.fields = fields[:]
	s.kept_apart = kept[:]
	return true, ""
}

// Whether a field's tag is `loom:"-"`: a field of a weave's state that the instance keeps and no
// snapshot carries, such as a deferred answer. Revived, it is zero.
@(private)
is_kept_apart :: proc "contextless" (tag: string) -> bool {
	for i := 0; i + 8 <= len(tag); i += 1 {
		if tag[i:i + 8] == `loom:"-"` && (i == 0 || tag[i - 1] == ' ') {
			return true
		}
	}
	return false
}

@(private)
union_cases :: proc(s: ^Shape, u: ^runtime.Type_Info_Union, names: []string) -> (bool, string) {
	if len(names) != 0 && len(names) != len(u.variants) {
		return false, words("%v names %v cases and has %v", s.id, len(names), len(u.variants))
	}
	s.tag_offset = u.tag_offset
	s.no_nil = u.no_nil
	if u.tag_type != nil {
		s.tag_size = u.tag_type.size
	}
	if u.tag_type == nil || u.shared_nil {
		return false, words("%v keeps no tag of its own (a union of pointers), so its case cannot be read", s.id)
	}
	cases := make([]Shape_Field, len(u.variants))
	for v, i in u.variants {
		f := Shape_Field{type = v, bare = is_nothing(v)}
		if len(names) != 0 {
			f.name = names[i]
		} else if named, ok := v.variant.(^runtime.Type_Info_Named); ok {
			f.name = named.name
			if !f.bare {
				nested, why := shape_locked(v)
				if nested == nil {
					delete(cases)
					return false, why
				}
				f.name = nested.name
			}
		} else {
			delete(cases)
			return false, words("%v's case %v is a %v, which has no shape name: name every case with declare", s.id, i, v.id)
		}
		cases[i] = f
	}
	s.fields = cases
	return true, ""
}

@(private)
enum_members :: proc(s: ^Shape, e: ^runtime.Type_Info_Enum) -> (bool, string) {
	members := make([]Shape_Field, len(e.names))
	for n, i in e.names {
		members[i] = Shape_Field{name = n, bare = true, value = i64(e.values[i])}
	}
	s.fields = members
	s.tag_size = e.base.size
	return true, ""
}

// Make the shape's schema through the door, from its fields' tokens.
@(private)
make_schema :: proc(s: ^Shape) -> (bool, string) {
	specs := make([]Field_Spec, len(s.fields), context.temp_allocator)
	tokens := make([dynamic][dynamic]Type_Token, context.temp_allocator)
	for &f, i in s.fields {
		specs[i] = Field_Spec{name = raw_data(f.name), name_len = c.size_t(len(f.name)), required = f.optional ? 0 : 1, carries = f.bare ? 0 : 1}
		if f.bare {
			continue
		}
		t := make([dynamic]Type_Token, context.temp_allocator)
		if why := type_tokens(f.type, &t); why != "" {
			return false, words("%v.%v: %v", s.id, f.name, why)
		}
		append(&tokens, t)
		specs[i].type = raw_data(t)
		specs[i].type_len = c.size_t(len(t))
	}
	out := Bytes_Out{data = make([dynamic]u8, context.temp_allocator)}
	form := s.form == .Record ? Door_Form.Record : Door_Form.Union
	st := loom_schema_make(form, raw_data(s.name), c.size_t(len(s.name)), s.version, raw_data(specs), c.size_t(len(specs)), &s.schema, sink_into(&out))
	if st != DOOR_OK {
		return false, words("%v: %v", s.id, string(out.data[:]))
	}
	return true, ""
}

// The tokens of a field's type, or why it has none.
@(private)
type_tokens :: proc(ti: ^runtime.Type_Info, out: ^[dynamic]Type_Token) -> string {
	if ti.id == typeid_of(any) {
		append(out, Type_Token{kind = .Any})
		return ""
	}
	if _, _, _, is_maybe := maybe_of(ti); is_maybe {
		return "a Maybe makes a field optional, and only as the field's own type"
	}
	if named, ok := ti.variant.(^runtime.Type_Info_Named); ok {
		#partial switch _ in named.base.variant {
		case ^runtime.Type_Info_Struct, ^runtime.Type_Info_Union, ^runtime.Type_Info_Enum:
			nested, why := shape_locked(ti)
			if nested == nil {
				return why
			}
			append(out, Type_Token{kind = nested.form == .Record ? .Message : .Union, shape = nested.schema})
			return ""
		}
		return type_tokens(named.base, out)
	}
	#partial switch v in ti.variant {
	case ^runtime.Type_Info_Integer:
		if v.signed && ti.size == 8 {
			append(out, Type_Token{kind = .Int})
			return ""
		}
	case ^runtime.Type_Info_Float:
		if ti.size == 8 {
			append(out, Type_Token{kind = .Float})
			return ""
		}
	case ^runtime.Type_Info_String:
		if !v.is_cstring && v.encoding == .UTF_8 {
			append(out, Type_Token{kind = .Text})
			return ""
		}
	case ^runtime.Type_Info_Boolean:
		if ti.size == 1 {
			append(out, Type_Token{kind = .Bool})
			return ""
		}
	case ^runtime.Type_Info_Slice:
		return list_tokens(v.elem, out)
	case ^runtime.Type_Info_Dynamic_Array:
		return list_tokens(v.elem, out)
	case ^runtime.Type_Info_Struct, ^runtime.Type_Info_Union, ^runtime.Type_Info_Enum:
		return words("a nested %v has no name: give it one, and it is a shape", ti.id)
	}
	return words("%v has no Loom kind (an integer is i64, a float f64)", ti.id)
}

@(private)
list_tokens :: proc(elem: ^runtime.Type_Info, out: ^[dynamic]Type_Token) -> string {
	if is_byte(elem) {
		append(out, Type_Token{kind = .Bytes})
		return ""
	}
	append(out, Type_Token{kind = .List})
	return type_tokens(elem, out)
}

@(private)
is_byte :: proc "contextless" (ti: ^runtime.Type_Info) -> bool {
	i, ok := ti.variant.(^runtime.Type_Info_Integer)
	return ok && !i.signed && ti.size == 1 && ti.id == typeid_of(u8)
}

// Whether `ti` is `Maybe(T)`: then its `T`, and where its tag is.
@(private)
maybe_of :: proc "contextless" (ti: ^runtime.Type_Info) -> (inner: ^runtime.Type_Info, tag_offset: uintptr, tag_size: int, ok: bool) {
	named, is_named := ti.variant.(^runtime.Type_Info_Named)
	if !is_named || named.pkg != "runtime" || len(named.name) < 6 || named.name[:6] != "Maybe(" {
		return nil, 0, 0, false
	}
	u, is_union := named.base.variant.(^runtime.Type_Info_Union)
	if !is_union || len(u.variants) != 1 || u.tag_type == nil || u.shared_nil {
		return nil, 0, 0, false
	}
	return u.variants[0], u.tag_offset, u.tag_type.size, true
}

@(private)
is_nothing :: proc "contextless" (ti: ^runtime.Type_Info) -> bool {
	base := runtime.type_info_base(ti)
	st, ok := base.variant.(^runtime.Type_Info_Struct)
	return ok && st.field_count == 1 && st.names[0] == "carries_nothing" && st.types[0].id == typeid_of([0]u8)
}

@(private)
free_shape :: proc(s: ^Shape) {
	if s.schema != nil {
		loom_schema_free(s.schema)
	}
	delete(s.fields, runtime.heap_allocator())
	delete(s.kept_apart, runtime.heap_allocator())
	free(s, runtime.heap_allocator())
}

@(fini, private)
free_shapes :: proc "contextless" () {
	context = runtime.default_context()
	context.allocator = runtime.heap_allocator()
	for _, s in shapes_made {
		free_shape(s)
	}
	delete(shapes_made)
	for _, d in shapes_declared {
		delete(d.name)
		for n in d.cases {
			delete(n)
		}
		delete(d.cases)
	}
	delete(shapes_declared)
	delete(shapes_making)
}

// A sentence, in the temp allocator.
@(private)
words :: proc(format: string, args: ..any) -> string {
	return fmt.tprintf(format, ..args)
}

// ---- encoding: Odin memory to a door value -------------------------------------------------------

// Where one datum goes: a value's field or case, or the end of a list.
@(private)
Cell_Target :: struct {
	value: ^Door_Value,
	index: c.size_t,
	list:  ^Door_List,
}

// The door value of the shape `s` holding what `data` points at, the caller's to free or give.
encode :: proc(s: ^Shape, data: rawptr) -> (^Door_Value, Door_Status) {
	v: ^Door_Value
	if st := loom_value_new(s.schema, &v); st != DOOR_OK {
		return nil, st
	}
	st := encode_into(s, v, data)
	if st != DOOR_OK {
		loom_value_free(v)
		return nil, st
	}
	return v, DOOR_OK
}

@(private)
encode_into :: proc(s: ^Shape, v: ^Door_Value, data: rawptr) -> Door_Status {
	switch s.form {
	case .Record:
		for f, i in s.fields {
			at := rawptr(uintptr(data) + f.offset)
			if f.optional && read_uint(rawptr(uintptr(at) + f.maybe_tag_offset), f.maybe_tag_size) == 0 {
				continue // nil: the field is absent
			}
			if st := encode_cell(Cell_Target{value = v, index = c.size_t(i)}, at, f.type); st != DOOR_OK {
				return st
			}
		}
	case .Union:
		i, held := union_case(s, data)
		if !held {
			return DOOR_OK // a union holding no case, which the gate refuses
		}
		if s.fields[i].bare {
			return loom_value_choose(v, c.size_t(i))
		}
		return encode_cell(Cell_Target{value = v, index = c.size_t(i)}, data, s.fields[i].type)
	case .Enumeration:
		e := read_int(data, s.tag_size)
		for f, i in s.fields {
			if f.value == e {
				return loom_value_choose(v, c.size_t(i))
			}
		}
		// A value the enum does not name holds no case, which the gate refuses.
	}
	return DOOR_OK
}

// The case a union value holds.
@(private)
union_case :: proc "contextless" (s: ^Shape, data: rawptr) -> (int, bool) {
	tag := int(read_uint(rawptr(uintptr(data) + s.tag_offset), s.tag_size))
	i := s.no_nil ? tag : tag - 1
	if i < 0 || i >= len(s.fields) {
		return 0, false
	}
	return i, true
}

@(private)
encode_cell :: proc(t: Cell_Target, data: rawptr, ti: ^runtime.Type_Info) -> Door_Status {
	if ti.id == typeid_of(any) {
		held := (^any)(data)^
		if held.data == nil {
			return DOOR_OK // an empty `any` leaves its field absent, for the gate to refuse
		}
		nested_shape, _ := shape_of(held.id)
		if nested_shape == nil {
			return DOOR_ERR_UNKNOWN
		}
		nested, st := encode(nested_shape, held.data)
		if st != DOOR_OK {
			return st
		}
		return put_value(t, nested)
	}
	if named, ok := ti.variant.(^runtime.Type_Info_Named); ok {
		#partial switch _ in named.base.variant {
		case ^runtime.Type_Info_Struct, ^runtime.Type_Info_Union, ^runtime.Type_Info_Enum:
			nested_shape, _ := shape_of(ti.id)
			if nested_shape == nil {
				return DOOR_ERR_UNKNOWN
			}
			nested, st := encode(nested_shape, data)
			if st != DOOR_OK {
				return st
			}
			return put_value(t, nested)
		}
		return encode_cell(t, data, named.base)
	}
	#partial switch v in ti.variant {
	case ^runtime.Type_Info_Integer:
		n := (^i64)(data)^
		return t.list != nil ? loom_list_add_int(t.list, n) : loom_value_set_int(t.value, t.index, n)
	case ^runtime.Type_Info_Float:
		n := (^f64)(data)^
		return t.list != nil ? loom_list_add_float(t.list, n) : loom_value_set_float(t.value, t.index, n)
	case ^runtime.Type_Info_Boolean:
		b: u32 = (^bool)(data)^ ? 1 : 0
		return t.list != nil ? loom_list_add_bool(t.list, b) : loom_value_set_bool(t.value, t.index, b)
	case ^runtime.Type_Info_String:
		s := (^string)(data)^
		return t.list != nil ? loom_list_add_text(t.list, raw_data(s), c.size_t(len(s))) : loom_value_set_text(t.value, t.index, raw_data(s), c.size_t(len(s)))
	case ^runtime.Type_Info_Slice:
		raw := (^runtime.Raw_Slice)(data)^
		return encode_elements(t, raw.data, raw.len, v.elem)
	case ^runtime.Type_Info_Dynamic_Array:
		raw := (^runtime.Raw_Dynamic_Array)(data)^
		return encode_elements(t, raw.data, raw.len, v.elem)
	}
	return DOOR_ERR_UNKNOWN
}

@(private)
encode_elements :: proc(t: Cell_Target, data: rawptr, n: int, elem: ^runtime.Type_Info) -> Door_Status {
	if is_byte(elem) {
		bytes := ([^]u8)(data)
		return t.list != nil ? loom_list_add_bytes(t.list, bytes, c.size_t(n)) : loom_value_set_bytes(t.value, t.index, bytes, c.size_t(n))
	}
	list: ^Door_List
	if st := loom_list_new(&list); st != DOOR_OK {
		return st
	}
	for i in 0 ..< n {
		at := rawptr(uintptr(data) + uintptr(i * elem.size))
		if st := encode_cell(Cell_Target{list = list}, at, elem); st != DOOR_OK {
			loom_list_free(list)
			return st
		}
	}
	return t.list != nil ? loom_list_add_list(t.list, list) : loom_value_set_list(t.value, t.index, list)
}

@(private)
put_value :: proc "contextless" (t: Cell_Target, nested: ^Door_Value) -> Door_Status {
	return t.list != nil ? loom_list_add_value(t.list, nested) : loom_value_set_value(t.value, t.index, nested)
}

// ---- decoding: an admitted door value to Odin memory ------------------------------------------------

// Write the admitted value `v` of shape `s` into `data`, which holds a zero value of `s`'s type.
// Strings, lists and an `any`'s value are made with `allocator`. False when the value is not the
// shape, which the gate that admitted it rules out.
decode :: proc(s: ^Shape, v: ^Door_Value, data: rawptr, allocator: mem.Allocator) -> bool {
	switch s.form {
	case .Record:
		for f, i in s.fields {
			at := rawptr(uintptr(data) + f.offset)
			if loom_value_has(v, c.size_t(i)) == 0 {
				if !f.optional {
					return false
				}
				continue
			}
			if !decode_cell(Cell_Source{value = v, index = c.size_t(i)}, at, f.type, allocator) {
				return false
			}
			if f.optional {
				write_uint(rawptr(uintptr(at) + f.maybe_tag_offset), f.maybe_tag_size, 1)
			}
		}
		return true
	case .Union:
		held: c.size_t
		if loom_value_chosen(v, &held) != DOOR_OK || int(held) >= len(s.fields) {
			return false
		}
		f := s.fields[held]
		if !f.bare && !decode_cell(Cell_Source{value = v, index = held}, data, f.type, allocator) {
			return false
		}
		write_uint(rawptr(uintptr(data) + s.tag_offset), s.tag_size, u64(s.no_nil ? int(held) : int(held) + 1))
		return true
	case .Enumeration:
		held: c.size_t
		if loom_value_chosen(v, &held) != DOOR_OK || int(held) >= len(s.fields) {
			return false
		}
		write_uint(data, s.tag_size, u64(s.fields[held].value))
		return true
	}
	return false
}

// Where one datum comes from: a value's field or case, or a list's element.
@(private)
Cell_Source :: struct {
	value: ^Door_Value,
	index: c.size_t,
	list:  ^Door_List,
}

@(private)
decode_cell :: proc(src: Cell_Source, data: rawptr, ti: ^runtime.Type_Info, allocator: mem.Allocator) -> bool {
	if ti.id == typeid_of(any) {
		nested: ^Door_Value
		if read_nested(src, &nested) != DOOR_OK {
			return false
		}
		held := shape_by_schema(loom_value_schema(nested))
		if held == nil {
			return false
		}
		info := type_info_of(held.id)
		memory, err := mem.alloc(info.size, info.align, allocator)
		if err != nil || !decode(held, nested, memory, allocator) {
			return false
		}
		(^any)(data)^ = any{data = memory, id = held.id}
		return true
	}
	if named, ok := ti.variant.(^runtime.Type_Info_Named); ok {
		#partial switch _ in named.base.variant {
		case ^runtime.Type_Info_Struct, ^runtime.Type_Info_Union, ^runtime.Type_Info_Enum:
			nested_shape, _ := shape_of(ti.id)
			nested: ^Door_Value
			if nested_shape == nil || read_nested(src, &nested) != DOOR_OK {
				return false
			}
			return decode(nested_shape, nested, data, allocator)
		}
		return decode_cell(src, data, named.base, allocator)
	}
	#partial switch v in ti.variant {
	case ^runtime.Type_Info_Integer:
		n: i64
		st := src.list != nil ? loom_list_int(src.list, src.index, &n) : loom_value_int(src.value, src.index, &n)
		(^i64)(data)^ = n
		return st == DOOR_OK
	case ^runtime.Type_Info_Float:
		n: f64
		st := src.list != nil ? loom_list_float(src.list, src.index, &n) : loom_value_float(src.value, src.index, &n)
		(^f64)(data)^ = n
		return st == DOOR_OK
	case ^runtime.Type_Info_Boolean:
		b: u32
		st := src.list != nil ? loom_list_bool(src.list, src.index, &b) : loom_value_bool(src.value, src.index, &b)
		(^bool)(data)^ = b != 0
		return st == DOOR_OK
	case ^runtime.Type_Info_String:
		text: [^]u8
		n: c.size_t
		st := src.list != nil ? loom_list_text(src.list, src.index, &text, &n) : loom_value_text(src.value, src.index, &text, &n)
		if st != DOOR_OK {
			return false
		}
		s, err := strings.clone(string(text[:n]), allocator)
		(^string)(data)^ = s
		return err == nil
	case ^runtime.Type_Info_Slice:
		return decode_elements(src, data, v.elem, false, allocator)
	case ^runtime.Type_Info_Dynamic_Array:
		return decode_elements(src, data, v.elem, true, allocator)
	}
	return false
}

@(private)
read_nested :: proc "contextless" (src: Cell_Source, out: ^^Door_Value) -> Door_Status {
	return src.list != nil ? loom_list_value(src.list, src.index, out) : loom_value_value(src.value, src.index, out)
}

@(private)
decode_elements :: proc(src: Cell_Source, data: rawptr, elem: ^runtime.Type_Info, dynamic_array: bool, allocator: mem.Allocator) -> bool {
	memory: rawptr
	n: int
	if is_byte(elem) {
		bytes: [^]u8
		len: c.size_t
		st := src.list != nil ? loom_list_bytes(src.list, src.index, &bytes, &len) : loom_value_bytes(src.value, src.index, &bytes, &len)
		if st != DOOR_OK {
			return false
		}
		n = int(len)
		if n > 0 {
			err: mem.Allocator_Error
			memory, err = mem.alloc(n, 1, allocator)
			if err != nil {
				return false
			}
			mem.copy(memory, bytes, n)
		}
	} else {
		list: ^Door_List
		st := src.list != nil ? loom_list_list(src.list, src.index, &list) : loom_value_list(src.value, src.index, &list)
		if st != DOOR_OK {
			return false
		}
		n = int(loom_list_len(list))
		if n > 0 {
			err: mem.Allocator_Error
			memory, err = mem.alloc(n * elem.size, elem.align, allocator)
			if err != nil {
				return false
			}
		}
		for i in 0 ..< n {
			at := rawptr(uintptr(memory) + uintptr(i * elem.size))
			if !decode_cell(Cell_Source{list = list, index = c.size_t(i)}, at, elem, allocator) {
				return false
			}
		}
	}
	if dynamic_array {
		(^runtime.Raw_Dynamic_Array)(data)^ = runtime.Raw_Dynamic_Array{data = memory, len = n, cap = n, allocator = allocator}
	} else {
		(^runtime.Raw_Slice)(data)^ = runtime.Raw_Slice{data = memory, len = n}
	}
	return true
}

// The Odin shape whose schema is `schema`, one definition with it; nil when this image has made
// none.
@(private)
shape_by_schema :: proc(schema: ^Door_Schema) -> ^Shape {
	sync.guard(&shapes_lock)
	for _, s in shapes_made {
		if loom_schema_same_identity(s.schema, schema) == 1 {
			return s
		}
	}
	return nil
}

// ---- integers of a size read and written in place -----------------------------------------------

@(private)
read_uint :: proc "contextless" (at: rawptr, size: int) -> u64 {
	switch size {
	case 1: return u64((^u8)(at)^)
	case 2: return u64((^u16)(at)^)
	case 4: return u64((^u32)(at)^)
	case 8: return (^u64)(at)^
	}
	return 0
}

@(private)
read_int :: proc "contextless" (at: rawptr, size: int) -> i64 {
	switch size {
	case 1: return i64((^i8)(at)^)
	case 2: return i64((^i16)(at)^)
	case 4: return i64((^i32)(at)^)
	case 8: return (^i64)(at)^
	}
	return 0
}

@(private)
write_uint :: proc "contextless" (at: rawptr, size: int, n: u64) {
	switch size {
	case 1: (^u8)(at)^ = u8(n)
	case 2: (^u16)(at)^ = u16(n)
	case 4: (^u32)(at)^ = u32(n)
	case 8: (^u64)(at)^ = n
	}
}

