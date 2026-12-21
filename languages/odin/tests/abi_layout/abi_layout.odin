// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The package's mirror of Loom's C ABI and C door, as Odin lays it out: each version and constant
// it names, and each mirrored struct's size and every field's offset, one line each, in the form
// tests/abi_layout.c prints the headers' own. tests/check_abi_mirror.cmake compares the two.
package abi_layout

import "base:runtime"
import "core:fmt"
import "core:strings"
import loom "../../loom"

layout :: proc(c_name: string, T: typeid) {
	ti := runtime.type_info_base(type_info_of(T))
	st := ti.variant.(^runtime.Type_Info_Struct)
	fmt.printfln("%s size %v", c_name, ti.size)
	for i in 0 ..< int(st.field_count) {
		fmt.printfln("%s.%s %v", c_name, st.names[i], st.offsets[i])
	}
}

value :: proc(name: string, v: i64) {
	fmt.printfln("%s %v", name, v)
}

main :: proc() {
	value("ZEN_ABI_VERSION", loom.ABI_VERSION)
	value("ZEN_ABI_OLDEST", loom.ABI_OLDEST)
	value("LOOM_C_VERSION", loom.DOOR_VERSION)
	value("ZEN_OK", i64(loom.ZEN_OK))
	value("ZEN_ERR", i64(loom.ZEN_ERR))
	value("ZEN_ERR_REFUSED", i64(loom.ZEN_ERR_REFUSED))
	value("ZEN_ERR_UNKNOWN_SCHEMA", i64(loom.ZEN_ERR_UNKNOWN_SCHEMA))
	value("ZEN_ERR_NO_TARGET", i64(loom.ZEN_ERR_NO_TARGET))
	value("ZEN_ERR_ROLE_AUTHORSHIP_DENIED", i64(loom.ZEN_ERR_ROLE_AUTHORSHIP_DENIED))
	value("ZEN_ERR_PENDING_PER_SENDER", i64(loom.ZEN_ERR_PENDING_PER_SENDER))
	value("ZEN_ERR_ASK_ENDED_NOT_ACCEPTED", i64(loom.ZEN_ERR_ASK_ENDED_NOT_ACCEPTED))
	value("ZEN_ERR_CALL_BASE", i64(loom.ZEN_ERR_CALL_BASE))
	value("ZEN_TURN_KNOWN", loom.ZEN_TURN_KNOWN)
	value("ZEN_PROV_ANSWER", i64(loom.Provenance.Answer))
	value("ZEN_PROV_ACTIVATION", i64(loom.Provenance.Activation))
	value("ZEN_PROV_DISPATCH_REFUSAL", i64(loom.Provenance.Dispatch_Refusal))
	value("ZEN_PROV_ASK_ENDED", i64(loom.Provenance.Ask_Ended))
	value("LOOM_OK", i64(loom.DOOR_OK))
	value("LOOM_ERR_ABSENT", i64(loom.DOOR_ERR_ABSENT))
	value("LOOM_ERR_UNKNOWN", i64(loom.DOOR_ERR_UNKNOWN))
	value("LOOM_REFUSED_BASE", i64(loom.DOOR_REFUSED_BASE))
	value("LOOM_REFUSED_UNKNOWN_SCHEMA", i64(loom.DOOR_REFUSED_UNKNOWN_SCHEMA))
	for k in loom.Door_Kind {
		fmt.printfln("LOOM_%s %v", strings.to_upper(fmt.tprintf("%v", k)), u32(k))
	}
	value("LOOM_FORM_RECORD", i64(loom.Door_Form.Record))
	value("LOOM_FORM_UNION", i64(loom.Door_Form.Union))
	layout("ZenByteSink", loom.Byte_Sink)
	layout("ZenSenseBy", loom.Sense_By)
	layout("ZenDelivery", loom.Delivery)
	layout("ZenHostApi", loom.Host_Api)
	layout("ZenWeaveAbi", loom.Weave_Abi)
	layout("LoomTypeToken", loom.Type_Token)
	layout("LoomFieldSpec", loom.Field_Spec)
}
