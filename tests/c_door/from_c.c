/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (c) 2026 Joshua DeMoss */

/*
 * The C door reached from a program written in C and compiled as C99, as a binding in another
 * language reaches it: a shape made, a value built, serialized, parsed, admitted and read back,
 * and forged bytes refused with the gate's reason. It proves the installed header is C and that
 * the library links from C with no C++ of the program's own. Exit 0 when every check holds; else
 * it names the first that did not, and exits 1.
 */

#include <zen/c/loom.h>

#include <stdio.h>
#include <string.h>

typedef struct Bytes {
    unsigned char data[256];
    size_t len;
    int lost;
} Bytes;

static void collect(void* ctx, const uint8_t* data, size_t len) {
    Bytes* b = (Bytes*)ctx;
    if (b->len + len > sizeof b->data) {
        b->lost = 1;
        return;
    }
    memcpy(b->data + b->len, data, len);
    b->len += len;
}

static int failed(const char* what, LoomStatus st) {
    fprintf(stderr, "c door from C: %s (%s)\n", what, loom_status_name(st));
    return 1;
}

int main(void) {
    LoomTypeToken int_t[1];
    LoomTypeToken text_t[1];
    LoomFieldSpec fields[2];
    LoomSchema* ping = NULL;
    LoomValue* value = NULL;
    LoomValue* back = NULL;
    LoomUnverified* claim = NULL;
    Bytes bytes;
    Bytes words;
    ZenByteSink to_bytes;
    ZenByteSink to_words;
    ZenByteSink none;
    LoomStatus st;
    int64_t seq = 0;
    const char* note = NULL;
    size_t note_len = 0;

    if (loom_c_version() < LOOM_C_VERSION) {
        fprintf(stderr, "c door from C: the library is older than its header\n");
        return 1;
    }
    memset(&bytes, 0, sizeof bytes);
    memset(&words, 0, sizeof words);
    to_bytes.ctx = &bytes;
    to_bytes.write = collect;
    to_words.ctx = &words;
    to_words.write = collect;
    none.ctx = NULL;
    none.write = NULL;

    int_t[0].kind = LOOM_INT;
    int_t[0].shape = NULL;
    text_t[0].kind = LOOM_TEXT;
    text_t[0].shape = NULL;
    fields[0].name = "seq";
    fields[0].name_len = 3;
    fields[0].type = int_t;
    fields[0].type_len = 1;
    fields[0].required = 1;
    fields[0].carries = 1;
    fields[1].name = "note";
    fields[1].name_len = 4;
    fields[1].type = text_t;
    fields[1].type_len = 1;
    fields[1].required = 0;
    fields[1].carries = 1;
    st = loom_schema_make(LOOM_FORM_RECORD, "Ping", 4, 1, fields, 2, &ping, to_words);
    if (st != LOOM_OK) {
        return failed("a shape was not made", st);
    }

    st = loom_value_new(ping, &value);
    if (st == LOOM_OK) {
        st = loom_value_set_int(value, 0, 7);
    }
    if (st == LOOM_OK) {
        st = loom_value_set_text(value, 1, "hello", 5);
    }
    if (st == LOOM_OK) {
        st = loom_serialize(value, to_bytes, to_words);
    }
    if (st != LOOM_OK || bytes.lost) {
        return failed("a value was not serialized", st);
    }
    loom_value_free(value);

    st = loom_parse(bytes.data, bytes.len, &claim);
    if (st == LOOM_OK) {
        st = loom_admit(claim, ping, NULL, &back, to_words);
    }
    if (st != LOOM_OK) {
        return failed("the value's own bytes were not admitted", st);
    }
    loom_unverified_free(claim);
    if (loom_value_int(back, 0, &seq) != LOOM_OK || seq != 7) {
        return failed("seq did not read back", LOOM_ERR);
    }
    if (loom_value_text(back, 1, &note, &note_len) != LOOM_OK || note_len != 5 ||
        memcmp(note, "hello", 5) != 0) {
        return failed("note did not read back", LOOM_ERR);
    }
    loom_value_free(back);

    /* The same bytes cut short: refused with the gate's reason, and no value. */
    back = NULL;
    st = loom_parse(bytes.data, bytes.len - 1, &claim);
    if (st == LOOM_OK) {
        st = loom_admit(claim, ping, NULL, &back, none);
    }
    loom_unverified_free(claim);
    if (st != LOOM_REFUSED_MALFORMED_BYTES && st != LOOM_REFUSED_MALFORMED_FIELD) {
        return failed("truncated bytes were not refused as malformed", st);
    }
    if (back != NULL) {
        return failed("a refusal handed back a value", st);
    }

    loom_schema_free(ping);
    puts("c door from C: ok");
    return 0;
}
