/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (c) 2026 Joshua DeMoss */

#ifndef ZEN_C_LOOM_H
#define ZEN_C_LOOM_H

/*
 * The C door: Loom's core reached from C, and from any language that calls C. Through it a
 * program builds schemas and finds them by name and version, builds values and reads them,
 * serializes them, parses bytes into a claim that has no accessors, and admits that claim through
 * Loom's one gate; and it writes the descriptions a loaded weave hands its host (the manifest,
 * the creation shape, the answer to the self-description door). Every one of those is Loom's own
 * code: the door holds no second wire format, no second schema identity and no second gate.
 * docs/reference/c-door.md
 *
 * It is a library of its own, `loom::c` (loom-c.so, loom-c.dll), built over the core with its
 * own C++ runtime inside it, so a program in another language links it the way it links any C
 * library. Only C crosses it: opaque handles, integers, byte ranges and ZenByteSink, never a C++
 * type and never an exception. Every function that can fail returns a LoomStatus, and a refusal
 * of the gate is the status of the gate's own reason, one status a reason (DOOR-02).
 *
 * Ownership is said by type. A non-const handle (`LoomValue*`) is the caller's, released with
 * its `_free`, or given to a function that says it takes it. A const handle (`const LoomValue*`)
 * is borrowed from the handle it was read from, and lives while that one does, unchanged: a
 * value read from another, a list read from a value, a schema read from a value. Strings and
 * byte ranges read out are borrowed the same way. Strings passed in are a pointer and a length
 * and need no terminator. Text is UTF-8.
 *
 * The door grows only by addition (DOOR-01): a function, a struct, a constant and a status keep
 * their name, their signature and their meaning for ever, and a new capability is a new name.
 * A program reads the library's own version with loom_c_version(). Valid C99 and C++.
 */

#include <zen/kernel/abi.h> /* ZenByteSink, which the door writes through as the seam does */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What the door exports, on the declaration as on the definition. */
#if defined(_WIN32)
#if defined(LOOM_C_BUILDING)
#define LOOM_C_API __declspec(dllexport)
#else
#define LOOM_C_API __declspec(dllimport)
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define LOOM_C_API __attribute__((visibility("default")))
#else
#define LOOM_C_API
#endif

/* The door's version, moved by every addition. A program built against this header compares it
 * with loom_c_version(), the library's, and refuses a library older than the header it was
 * built against: a function it names may not be there. */
#define LOOM_C_VERSION 1u

LOOM_C_API uint32_t loom_c_version(void);

/* ---- statuses ------------------------------------------------------------------------------ */

/* 0 is OK and negatives are refusals, each one cause, never shared. A reader meeting a status it
 * does not know reads it as a refusal, never as success. The words of a refusal, where it has
 * any, go to the `words` sink the function takes. */
typedef int32_t LoomStatus;
enum {
    LOOM_OK = 0,
    /* A failure the door could not name otherwise; its words say what it was. */
    LOOM_ERR = -1,
    /* A null handle where one is needed, an index past the end, or a length past what it says. */
    LOOM_ERR_ARGUMENT = -2,
    /* The field, the case or the element read holds nothing. */
    LOOM_ERR_ABSENT = -3,
    /* The field read, or set, is not of the kind the function names. */
    LOOM_ERR_KIND = -4,
    /* A shape could not be made as asked: two fields of one name, a nested shape of the wrong
     * form, a union with no case. Its words say which. */
    LOOM_ERR_SHAPE = -5,
    /* A registry already holds another definition of this (name, version). */
    LOOM_ERR_CONFLICT = -6,
    /* The value does not conform to its own shape, so it has no canonical bytes. */
    LOOM_ERR_NOT_CONFORMING = -7,
    /* The memory to carry it out was not there. */
    LOOM_ERR_NO_MEMORY = -8,
    /* Nothing of that name and version is known where it was looked for. */
    LOOM_ERR_UNKNOWN = -9,

    /* The gate's refusals: LOOM_REFUSED_BASE minus loom::ErrorKind's enumerator, one each. */
    LOOM_REFUSED_BASE = -100,
    LOOM_REFUSED_SCHEMA_MISMATCH = -101, /* the claim is not the shape this door admits */
    LOOM_REFUSED_UNKNOWN_SCHEMA = -102,  /* a claim names a shape nothing here holds */
    LOOM_REFUSED_MISSING_FIELD = -103,   /* a required field is absent */
    LOOM_REFUSED_TYPE_MISMATCH = -104,   /* a field holds the wrong kind */
    LOOM_REFUSED_NULL_MESSAGE = -105,    /* a nested value is null */
    LOOM_REFUSED_MALFORMED_BYTES = -106, /* the bytes are no Zen envelope */
    LOOM_REFUSED_MALFORMED_FIELD = -107, /* a field's bytes could not be decoded */
    LOOM_REFUSED_UNKNOWN_FIELD = -108,   /* compat JSON names a field the shape does not */
    LOOM_REFUSED_NO_CASE = -109,         /* a union holds none of its cases */
    LOOM_REFUSED_SEVERAL_CASES = -110,   /* compat JSON names more than one case */
    LOOM_REFUSED_TOO_LARGE = -111        /* more cells than any decode admits */
};

/* The stable spelling of a status, for a person ("refused: MissingField"); "?" for one this
 * library does not know. Never null, and never to be freed. */
LOOM_C_API const char* loom_status_name(LoomStatus status);

/* ---- kinds and forms ----------------------------------------------------------------------- */

/* A field's kind: loom::Kind's enumerators, kept with their numbers (zen/kind.hpp). */
typedef uint32_t LoomKind;
enum {
    LOOM_INT = 0,
    LOOM_FLOAT = 1,
    LOOM_TEXT = 2,
    LOOM_BOOL = 3,
    LOOM_BYTES = 4,
    LOOM_MESSAGE = 5,
    LOOM_LIST = 6,
    LOOM_UNION = 7,
    LOOM_ANY = 8
};

/* A shape's form: a record holds any of its fields, a union exactly one of its cases. */
typedef uint32_t LoomForm;
enum { LOOM_FORM_RECORD = 0, LOOM_FORM_UNION = 1 };

/* ---- schemas ------------------------------------------------------------------------------- */

/* A shape: immutable once made, shared by every value that claims it. */
typedef struct LoomSchema LoomSchema;

/* One token of a type, in the order a manifest writes a type: a scalar or Any is one token; a
 * nested shape is one token naming it, its kind LOOM_MESSAGE for a record and
 * LOOM_UNION for a union; a list is one LOOM_LIST token followed by its element's
 * tokens. `shape` is set only for a nested shape's token. */
typedef struct LoomTypeToken {
    LoomKind kind;
    const LoomSchema* shape;
} LoomTypeToken;

/* One field of a record, or one case of a union, as it is made. A record's field always carries
 * a type; `required` 0 makes it optional. A union's case is required, and carries a type unless
 * `carries` is 0, when its tokens are not read: an enumeration's member. */
typedef struct LoomFieldSpec {
    const char* name;
    size_t name_len;
    const LoomTypeToken* type;
    size_t type_len;
    uint32_t required;
    uint32_t carries;
} LoomFieldSpec;

/* Make a shape of `form` from its fields, in order, as SchemaBuilder makes one: its content id
 * is the one a C++ definition of the same name, version and fields has (GATE-04). A shape that
 * cannot be made is LOOM_ERR_SHAPE, with the words saying why. */
LOOM_C_API LoomStatus loom_schema_make(LoomForm form, const char* name, size_t name_len,
                                       uint32_t version, const LoomFieldSpec* fields,
                                       size_t field_count, LoomSchema** out, ZenByteSink words);

/* Another handle on the same shape, which the caller frees. */
LOOM_C_API LoomStatus loom_schema_copy(const LoomSchema* schema, LoomSchema** out);
LOOM_C_API void loom_schema_free(LoomSchema* schema);

LOOM_C_API void loom_schema_name(const LoomSchema* schema, const char** name, size_t* len);
LOOM_C_API uint32_t loom_schema_version(const LoomSchema* schema);
LOOM_C_API LoomForm loom_schema_form(const LoomSchema* schema);
/* The 64-bit content id of the shape's normalized structure. */
LOOM_C_API uint64_t loom_schema_content_id(const LoomSchema* schema);
/* A record's fields, or a union's cases. */
LOOM_C_API size_t loom_schema_field_count(const LoomSchema* schema);
/* The field's or case's position, LOOM_ERR_UNKNOWN when the shape names none such. */
LOOM_C_API LoomStatus loom_schema_field_index(const LoomSchema* schema, const char* name,
                                              size_t name_len, size_t* index);

/* One field of a shape, read back. `kind` is its type's first token; `shape` the nested shape
 * when that is one (borrowed from `schema`); a list's element is read with
 * loom_schema_field_type. */
typedef struct LoomFieldInfo {
    const char* name;
    size_t name_len;
    LoomKind kind;
    const LoomSchema* shape;
    uint32_t required;
    uint32_t carries;
} LoomFieldInfo;

LOOM_C_API LoomStatus loom_schema_field(const LoomSchema* schema, size_t index,
                                        LoomFieldInfo* info);
/* The field's whole type as tokens, at most `capacity` of them; `count` says how many it has,
 * so a caller whose array was short asks again with one that holds them all. */
LOOM_C_API LoomStatus loom_schema_field_type(const LoomSchema* schema, size_t index,
                                             LoomTypeToken* tokens, size_t capacity,
                                             size_t* count);
/* Whether two shapes are one definition: name, version, content id and structure (GATE-04).
 * 1 or 0. */
LOOM_C_API uint32_t loom_schema_same_identity(const LoomSchema* a, const LoomSchema* b);

/* A shape of Loom's own vocabulary, found by name and version: the descriptions a loaded weave
 * writes (zen.Manifest, zen.Creation, zen.ShapeDesc, zen.CapabilityAsk), the shape its lifecycle
 * policy has (LifecyclePolicy), and the shapes Loom delivers to one (zen.AskEnded,
 * zen.DispatchRefused, zen.DescribeAccepted, zen.AcceptedShapes, zen.Ack, zen.Refused,
 * zen.Result), with every shape they nest. LOOM_ERR_UNKNOWN for any other. */
LOOM_C_API LoomStatus loom_known_schema(const char* name, size_t name_len, uint32_t version,
                                        LoomSchema** out);

/* ---- registries ---------------------------------------------------------------------------- */

/* A set of shapes found by name and version, each held as one definition: what the gate resolves
 * an open field (LOOM_ANY) against, and what a claim's shape is looked up in. */
typedef struct LoomRegistry LoomRegistry;

LOOM_C_API LoomStatus loom_registry_new(LoomRegistry** out);
LOOM_C_API void loom_registry_free(LoomRegistry* registry);
/* Hold `schema` for the registry's lifetime. The same definition again changes nothing; another
 * definition of its (name, version) is LOOM_ERR_CONFLICT, and the one held stays. */
LOOM_C_API LoomStatus loom_registry_add(LoomRegistry* registry, const LoomSchema* schema,
                                        ZenByteSink words);
/* The shape held for (name, version), as a handle the caller frees; LOOM_ERR_UNKNOWN if none. */
LOOM_C_API LoomStatus loom_registry_find(const LoomRegistry* registry, const char* name,
                                         size_t name_len, uint32_t version, LoomSchema** out);

/* ---- values -------------------------------------------------------------------------------- */

/* A value claiming a shape. One the caller makes can be changed until it is placed in another
 * value or list, or admitted; a value the gate admitted, and every value read from it, never
 * changes. Making one checks nothing: the gate does. */
typedef struct LoomValue LoomValue;
/* A list's elements, all of one type. */
typedef struct LoomList LoomList;

/* An empty value of `schema`: every field absent, a union holding no case. */
LOOM_C_API LoomStatus loom_value_new(const LoomSchema* schema, LoomValue** out);
LOOM_C_API void loom_value_free(LoomValue* value);
/* The shape the value claims, borrowed from it. */
LOOM_C_API const LoomSchema* loom_value_schema(const LoomValue* value);

/* Set field `index` of a record, or hold case `index` of a union (which lets go of the case held
 * before). Kept as given: the gate judges it later. LOOM_ERR_ARGUMENT for an index the shape does
 * not have, LOOM_ERR_KIND for a union's case that carries nothing (loom_value_choose holds one).
 * The `_value` and `_list` forms take the value or list they are given, whatever they return; only
 * a value given to itself is refused, LOOM_ERR_ARGUMENT, and stays the caller's. */
LOOM_C_API LoomStatus loom_value_set_int(LoomValue* value, size_t index, int64_t v);
LOOM_C_API LoomStatus loom_value_set_float(LoomValue* value, size_t index, double v);
LOOM_C_API LoomStatus loom_value_set_bool(LoomValue* value, size_t index, uint32_t v);
LOOM_C_API LoomStatus loom_value_set_text(LoomValue* value, size_t index, const char* text,
                                          size_t len);
LOOM_C_API LoomStatus loom_value_set_bytes(LoomValue* value, size_t index, const uint8_t* data,
                                           size_t len);
LOOM_C_API LoomStatus loom_value_set_value(LoomValue* value, size_t index, LoomValue* nested);
LOOM_C_API LoomStatus loom_value_set_list(LoomValue* value, size_t index, LoomList* list);
/* Hold a union's case that carries nothing. LOOM_ERR_KIND for a record, or a case that carries
 * a value. */
LOOM_C_API LoomStatus loom_value_choose(LoomValue* value, size_t index);

/* Whether field `index` is present, or for a union whether case `index` is the one held: 1 or 0. */
LOOM_C_API uint32_t loom_value_has(const LoomValue* value, size_t index);
/* A union's held case; LOOM_ERR_ABSENT when it holds none, LOOM_ERR_KIND for a record. */
LOOM_C_API LoomStatus loom_value_chosen(const LoomValue* value, size_t* index);
/* The kind the field's datum holds: LOOM_ERR_ABSENT when the field holds none. */
LOOM_C_API LoomStatus loom_value_kind(const LoomValue* value, size_t index, LoomKind* kind);

/* Read field `index`: LOOM_ERR_ABSENT when it holds nothing, LOOM_ERR_KIND when it holds another
 * kind. What comes out is borrowed from `value`. A nested record or union, and an open field's
 * value, are read with `_value`. */
LOOM_C_API LoomStatus loom_value_int(const LoomValue* value, size_t index, int64_t* out);
LOOM_C_API LoomStatus loom_value_float(const LoomValue* value, size_t index, double* out);
LOOM_C_API LoomStatus loom_value_bool(const LoomValue* value, size_t index, uint32_t* out);
LOOM_C_API LoomStatus loom_value_text(const LoomValue* value, size_t index, const char** text,
                                      size_t* len);
LOOM_C_API LoomStatus loom_value_bytes(const LoomValue* value, size_t index,
                                       const uint8_t** data, size_t* len);
LOOM_C_API LoomStatus loom_value_value(const LoomValue* value, size_t index,
                                       const LoomValue** nested);
LOOM_C_API LoomStatus loom_value_list(const LoomValue* value, size_t index,
                                      const LoomList** list);

/* An empty list, for a list field or a list in a list. */
LOOM_C_API LoomStatus loom_list_new(LoomList** out);
LOOM_C_API void loom_list_free(LoomList* list);
/* Append one element. The `_value` and `_list` forms take what they are given; only a list given
 * to itself is refused, LOOM_ERR_ARGUMENT, and stays the caller's. */
LOOM_C_API LoomStatus loom_list_add_int(LoomList* list, int64_t v);
LOOM_C_API LoomStatus loom_list_add_float(LoomList* list, double v);
LOOM_C_API LoomStatus loom_list_add_bool(LoomList* list, uint32_t v);
LOOM_C_API LoomStatus loom_list_add_text(LoomList* list, const char* text, size_t len);
LOOM_C_API LoomStatus loom_list_add_bytes(LoomList* list, const uint8_t* data, size_t len);
LOOM_C_API LoomStatus loom_list_add_value(LoomList* list, LoomValue* nested);
LOOM_C_API LoomStatus loom_list_add_list(LoomList* list, LoomList* inner);

LOOM_C_API size_t loom_list_len(const LoomList* list);
/* Read element `at`, as a field is read: LOOM_ERR_ARGUMENT past the end, LOOM_ERR_KIND for
 * another kind. */
LOOM_C_API LoomStatus loom_list_kind(const LoomList* list, size_t at, LoomKind* kind);
LOOM_C_API LoomStatus loom_list_int(const LoomList* list, size_t at, int64_t* out);
LOOM_C_API LoomStatus loom_list_float(const LoomList* list, size_t at, double* out);
LOOM_C_API LoomStatus loom_list_bool(const LoomList* list, size_t at, uint32_t* out);
LOOM_C_API LoomStatus loom_list_text(const LoomList* list, size_t at, const char** text,
                                     size_t* len);
LOOM_C_API LoomStatus loom_list_bytes(const LoomList* list, size_t at, const uint8_t** data,
                                      size_t* len);
LOOM_C_API LoomStatus loom_list_value(const LoomList* list, size_t at, const LoomValue** nested);
LOOM_C_API LoomStatus loom_list_list(const LoomList* list, size_t at, const LoomList** inner);

/* ---- bytes, claims and the gate ------------------------------------------------------------ */

/* Bytes parsed but not admitted: a claim, a shape's name and version, and nothing readable. The
 * one way from here to a value is loom_admit (GATE-01). */
typedef struct LoomUnverified LoomUnverified;

/* The value's canonical native bytes, written to `sink` whole (one value has exactly one byte
 * representation). LOOM_ERR_NOT_CONFORMING for a value that does not conform to its own shape,
 * and nothing written. */
LOOM_C_API LoomStatus loom_serialize(const LoomValue* value, ZenByteSink sink, ZenByteSink words);
/* The value as Loom's compat JSON, for a person or a peer that reads JSON. */
LOOM_C_API LoomStatus loom_serialize_json(const LoomValue* value, ZenByteSink sink,
                                          ZenByteSink words);

/* Parse native bytes, whatever they hold: hostile, truncated or random bytes make a claim the
 * gate refuses, never a crash. Fails only for want of memory. */
LOOM_C_API LoomStatus loom_parse(const uint8_t* bytes, size_t len, LoomUnverified** out);
/* Parse compat JSON the same way. */
LOOM_C_API LoomStatus loom_parse_json(const char* text, size_t len, LoomUnverified** out);
LOOM_C_API void loom_unverified_free(LoomUnverified* claim);
/* Whether the bytes were a well-formed envelope: 1 or 0. One that is not names nothing. */
LOOM_C_API uint32_t loom_unverified_well_formed(const LoomUnverified* claim);
/* The shape the bytes claim to be, borrowed from `claim`; an empty name and version 0 for bytes
 * that are no envelope. A claim, not a fact, until admitted. */
LOOM_C_API void loom_unverified_claim(const LoomUnverified* claim, const char** name,
                                      size_t* name_len, uint32_t* version);

/* THE GATE. Admit `claim` at `door`: its claim must be `door`'s shape and its body a
 * well-formed instance of it, recursing into every nested value and list. An open field's value
 * is resolved against `open`, a registry, or refused LOOM_REFUSED_UNKNOWN_SCHEMA when `open` is
 * null. Admitted, `out` is the value, the caller's; refused, it is null, the status is the
 * gate's reason and `words` its rendering ("hp: expected Int, got Text"). */
LOOM_C_API LoomStatus loom_admit(const LoomUnverified* claim, const LoomSchema* door,
                                 const LoomRegistry* open, LoomValue** out, ZenByteSink words);
/* The same gate, the door being the shape `registry` holds for the claim's (name, version). */
LOOM_C_API LoomStatus loom_admit_known(const LoomUnverified* claim, const LoomRegistry* registry,
                                       LoomValue** out, ZenByteSink words);
/* The same gate for a value made in memory, which it takes: admitted, `out` is that value. */
LOOM_C_API LoomStatus loom_admit_value(LoomValue* candidate, const LoomSchema* door,
                                       const LoomRegistry* open, LoomValue** out,
                                       ZenByteSink words);

/* ---- what a loaded weave describes ----------------------------------------------------------- */

/* The zen.Manifest version this library writes, and the oldest a host of it reads. */
LOOM_C_API uint32_t loom_manifest_version(void);
LOOM_C_API uint32_t loom_manifest_oldest(void);

/* The manifest a loaded weave's `describe` slot writes (zen/kernel/schema_codec.hpp): what it
 * accepts, its state's shape, what it asks for, what it emits and the functions it provides,
 * each `provided_inputs[i]` answering `provided_outputs[i]`. `requests` is a zen.CapabilityAsk
 * value, or null for no ask; it is read, not taken. The manifest is written at `version`, and
 * LOOM_ERR_ARGUMENT for one this library does not write or one with no section for what is
 * given. Every shape the declared ones nest travels with them. */
LOOM_C_API LoomStatus loom_manifest_make(const LoomSchema* const* accepted, size_t accepted_count,
                                         const LoomSchema* state, const LoomValue* requests,
                                         const LoomSchema* const* emitted, size_t emitted_count,
                                         const LoomSchema* const* provided_inputs,
                                         const LoomSchema* const* provided_outputs,
                                         size_t provided_count, uint32_t version, LoomValue** out,
                                         ZenByteSink words);

/* The zen.Creation a weave's `describe_creation` slot writes for the shape it is made with. */
LOOM_C_API LoomStatus loom_creation_make(const LoomSchema* shape, LoomValue** out);

/* The zen.AcceptedShapes a weave answers zen.DescribeAccepted with: these shapes, and every
 * shape they nest. */
LOOM_C_API LoomStatus loom_accepted_shapes_make(const LoomSchema* const* accepted, size_t count,
                                                LoomValue** out);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ZEN_C_LOOM_H */
