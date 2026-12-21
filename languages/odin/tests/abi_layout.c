/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (c) 2026 Joshua DeMoss */

/*
 * Loom's C ABI and C door as the headers lay them out: each version and constant the Odin package
 * mirrors, and each mirrored struct's size and every field's offset, one line each, in the form
 * abi_layout/abi_layout.odin prints the package's own. check_abi_mirror.cmake compares the two.
 */

#include <zen/c/loom.h>

#include <stddef.h>
#include <stdio.h>

#define VALUE(name) printf("%s %lld\n", #name, (long long)(name))
#define SIZE(type) printf("%s size %zu\n", #type, sizeof(type))
#define FIELD(type, field) printf("%s.%s %zu\n", #type, #field, offsetof(type, field))

int main(void) {
    VALUE(ZEN_ABI_VERSION);
    VALUE(ZEN_ABI_OLDEST);
    VALUE(LOOM_C_VERSION);
    VALUE(ZEN_OK);
    VALUE(ZEN_ERR);
    VALUE(ZEN_ERR_REFUSED);
    VALUE(ZEN_ERR_UNKNOWN_SCHEMA);
    VALUE(ZEN_ERR_NO_TARGET);
    VALUE(ZEN_ERR_ROLE_AUTHORSHIP_DENIED);
    VALUE(ZEN_ERR_PENDING_PER_SENDER);
    VALUE(ZEN_ERR_ASK_ENDED_NOT_ACCEPTED);
    VALUE(ZEN_ERR_CALL_BASE);
    VALUE(ZEN_TURN_KNOWN);
    VALUE(ZEN_PROV_ANSWER);
    VALUE(ZEN_PROV_ACTIVATION);
    VALUE(ZEN_PROV_DISPATCH_REFUSAL);
    VALUE(ZEN_PROV_ASK_ENDED);
    VALUE(LOOM_OK);
    VALUE(LOOM_ERR_ABSENT);
    VALUE(LOOM_ERR_UNKNOWN);
    VALUE(LOOM_REFUSED_BASE);
    VALUE(LOOM_REFUSED_UNKNOWN_SCHEMA);
    VALUE(LOOM_INT);
    VALUE(LOOM_FLOAT);
    VALUE(LOOM_TEXT);
    VALUE(LOOM_BOOL);
    VALUE(LOOM_BYTES);
    VALUE(LOOM_MESSAGE);
    VALUE(LOOM_LIST);
    VALUE(LOOM_UNION);
    VALUE(LOOM_ANY);
    VALUE(LOOM_FORM_RECORD);
    VALUE(LOOM_FORM_UNION);

    SIZE(ZenByteSink);
    FIELD(ZenByteSink, ctx);
    FIELD(ZenByteSink, write);
    SIZE(ZenSenseBy);
    FIELD(ZenSenseBy, size);
    FIELD(ZenSenseBy, author_life_is_current);
    FIELD(ZenSenseBy, author_incarnation_is_current);
    FIELD(ZenSenseBy, role_holder_is_current);
    FIELD(ZenSenseBy, author);
    FIELD(ZenSenseBy, author_life);
    FIELD(ZenSenseBy, author_incarnation);
    FIELD(ZenSenseBy, revision);
    SIZE(ZenDelivery);
    FIELD(ZenDelivery, size);
    FIELD(ZenDelivery, provenance);
    FIELD(ZenDelivery, sender);
    FIELD(ZenDelivery, reply_to);
    FIELD(ZenDelivery, correlation);
    FIELD(ZenDelivery, attested_sequence);
    FIELD(ZenDelivery, authored_role);
    FIELD(ZenDelivery, addressed_role);
    FIELD(ZenDelivery, turn);
    FIELD(ZenDelivery, turn_ms);
    FIELD(ZenDelivery, turn_date_ms);
    SIZE(ZenHostApi);
    FIELD(ZenHostApi, size);
    FIELD(ZenHostApi, ctx);
    FIELD(ZenHostApi, send);
    FIELD(ZenHostApi, publish);
    FIELD(ZenHostApi, send_to_role);
    FIELD(ZenHostApi, defer_answer);
    FIELD(ZenHostApi, answer_deferred);
    FIELD(ZenHostApi, release_deferred);
    FIELD(ZenHostApi, answer);
    FIELD(ZenHostApi, role_send);
    FIELD(ZenHostApi, role_send_to_role);
    FIELD(ZenHostApi, role_publish);
    FIELD(ZenHostApi, sense_claim);
    FIELD(ZenHostApi, sense_role_claim);
    FIELD(ZenHostApi, sense_observe);
    FIELD(ZenHostApi, sense_observe_role);
    FIELD(ZenHostApi, sense_offer);
    FIELD(ZenHostApi, ask);
    FIELD(ZenHostApi, call);
    SIZE(ZenWeaveAbi);
    FIELD(ZenWeaveAbi, abi_version);
    FIELD(ZenWeaveAbi, size);
    FIELD(ZenWeaveAbi, host_size);
    FIELD(ZenWeaveAbi, manifest_version);
    FIELD(ZenWeaveAbi, create);
    FIELD(ZenWeaveAbi, destroy);
    FIELD(ZenWeaveAbi, describe);
    FIELD(ZenWeaveAbi, snapshot);
    FIELD(ZenWeaveAbi, policy);
    FIELD(ZenWeaveAbi, revive);
    FIELD(ZenWeaveAbi, handle);
    FIELD(ZenWeaveAbi, claim_published);
    FIELD(ZenWeaveAbi, describe_creation);
    FIELD(ZenWeaveAbi, create_with);
    FIELD(ZenWeaveAbi, provide);
    SIZE(LoomTypeToken);
    FIELD(LoomTypeToken, kind);
    FIELD(LoomTypeToken, shape);
    SIZE(LoomFieldSpec);
    FIELD(LoomFieldSpec, name);
    FIELD(LoomFieldSpec, name_len);
    FIELD(LoomFieldSpec, type);
    FIELD(LoomFieldSpec, type_len);
    FIELD(LoomFieldSpec, required);
    FIELD(LoomFieldSpec, carries);
    return 0;
}
