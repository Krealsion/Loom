// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The C door over Loom's core (include/zen/c/loom.h). Every function is a thin wrapper: the
// schema, the value, the codecs and the gate are the core's own, and this file only turns their
// C++ types into handles and their exceptions into statuses. Nothing thrown leaves a function
// here (DOOR-02), so each body runs inside `guarded`.
//
// The handles are the core's own objects behind opaque names, never wrappers: a LoomSchema is a
// std::shared_ptr<const loom::Schema>, a LoomValue a loom::Value, a LoomList a loom::Cell::Array,
// a LoomUnverified a loom::Unverified and a LoomRegistry a loom::Registry. So a handle read from
// another (a value's shape, a nested value, a list) is the address of the object that holds it,
// borrowed for as long as its holder lives, and costs nothing.

#define LOOM_C_BUILDING 1
#include <zen/c/loom.h>

#include <zen/gate.hpp>
#include <zen/kernel/schema_codec.hpp>
#include <zen/registry.hpp>
#include <zen/schema.hpp>
#include <zen/serialize.hpp>
#include <zen/switchboard/switchboard.hpp> // lifecycle_policy_schema
#include <zen/value.hpp>
#include <zen/weave/ask_ended.hpp>
#include <zen/weave/describe.hpp>
#include <zen/weave/dispatch_refusal.hpp>
#include <zen/weave/standard_shapes.hpp>

#include <cstdint>
#include <exception>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The opaque names, given a meaning on this side only.
struct LoomSchema;
struct LoomValue;
struct LoomList;
struct LoomUnverified;
struct LoomRegistry;

namespace {

using SchemaPtr = std::shared_ptr<const loom::Schema>;

SchemaPtr* schema_of(LoomSchema* s) { return reinterpret_cast<SchemaPtr*>(s); }
const SchemaPtr* schema_of(const LoomSchema* s) { return reinterpret_cast<const SchemaPtr*>(s); }
LoomSchema* handle_of(SchemaPtr* s) { return reinterpret_cast<LoomSchema*>(s); }
const LoomSchema* handle_of(const SchemaPtr* s) { return reinterpret_cast<const LoomSchema*>(s); }

loom::Value* value_of(LoomValue* v) { return reinterpret_cast<loom::Value*>(v); }
const loom::Value* value_of(const LoomValue* v) { return reinterpret_cast<const loom::Value*>(v); }
LoomValue* handle_of(loom::Value* v) { return reinterpret_cast<LoomValue*>(v); }
const LoomValue* handle_of(const loom::Value* v) { return reinterpret_cast<const LoomValue*>(v); }

loom::Cell::Array* list_of(LoomList* l) { return reinterpret_cast<loom::Cell::Array*>(l); }
const loom::Cell::Array* list_of(const LoomList* l) {
    return reinterpret_cast<const loom::Cell::Array*>(l);
}
LoomList* handle_of(loom::Cell::Array* l) { return reinterpret_cast<LoomList*>(l); }
const LoomList* handle_of(const loom::Cell::Array* l) { return reinterpret_cast<const LoomList*>(l); }

loom::Unverified* claim_of(LoomUnverified* u) { return reinterpret_cast<loom::Unverified*>(u); }
const loom::Unverified* claim_of(const LoomUnverified* u) {
    return reinterpret_cast<const loom::Unverified*>(u);
}
loom::Registry* registry_of(LoomRegistry* r) { return reinterpret_cast<loom::Registry*>(r); }
const loom::Registry* registry_of(const LoomRegistry* r) {
    return reinterpret_cast<const loom::Registry*>(r);
}

void say(ZenByteSink words, std::string_view text) {
    if (words.write != nullptr && !text.empty()) {
        words.write(words.ctx, reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    }
}

void write_bytes(ZenByteSink sink, const std::string& bytes) {
    if (sink.write != nullptr) {
        sink.write(sink.ctx, reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
    }
}

/// Run `body`, which returns a status, with every exception it throws turned into one and its
/// words written to `words`: nothing thrown crosses the door.
template <class Body>
LoomStatus guarded(ZenByteSink words, Body&& body) noexcept {
    try {
        return body();
    } catch (const std::bad_alloc&) {
        return LOOM_ERR_NO_MEMORY;
    } catch (const loom::SchemaConflict& e) {
        say(words, e.what());
        return LOOM_ERR_CONFLICT;
    } catch (const std::exception& e) {
        say(words, e.what());
        return LOOM_ERR;
    } catch (...) {
        return LOOM_ERR;
    }
}

template <class Body>
LoomStatus guarded(Body&& body) noexcept {
    return guarded(ZenByteSink{nullptr, nullptr}, std::forward<Body>(body));
}

/// The gate's reason as its status: one status a reason (DOOR-02).
LoomStatus refusal_status(loom::ErrorKind kind) {
    return static_cast<LoomStatus>(LOOM_REFUSED_BASE - static_cast<int>(kind));
}

LoomStatus admission_out(loom::Admission a, LoomValue** out, ZenByteSink words) {
    if (!a.ok()) {
        const loom::Error& e = a.first_error();
        say(words, e.message());
        return refusal_status(e.kind);
    }
    *out = handle_of(new loom::Value(std::move(a).value()));
    return LOOM_OK;
}

std::string_view text_of(const char* data, std::size_t len) {
    return data == nullptr ? std::string_view() : std::string_view(data, len);
}

/// A type made from its tokens, in a manifest's order; `at` moves past what it read.
loom::TypeRef type_from(const LoomTypeToken* tokens, std::size_t count, std::size_t& at, int depth) {
    if (depth > loom::kMaxTypeDepth) {
        throw std::invalid_argument("a type nested deeper than " +
                                    std::to_string(loom::kMaxTypeDepth) + " lists");
    }
    if (at >= count) {
        throw std::invalid_argument("a type's tokens end before the type does");
    }
    if (tokens == nullptr) {
        // A field that says it carries `count` tokens but gives a null pointer for them: the
        // door's own misuse, refused as a shape that cannot be made (DOOR-02), never read
        // through the null pointer.
        throw std::invalid_argument("a field's type names tokens but its pointer is null");
    }
    const LoomTypeToken t = tokens[at++];
    switch (t.kind) {
    case LOOM_INT:
    case LOOM_FLOAT:
    case LOOM_TEXT:
    case LOOM_BOOL:
    case LOOM_BYTES:
    case LOOM_ANY:
        return loom::type_of(static_cast<loom::Kind>(t.kind));
    case LOOM_MESSAGE:
    case LOOM_UNION: {
        if (t.shape == nullptr) {
            throw std::invalid_argument("a nested shape's token names no shape");
        }
        const SchemaPtr& nested = *schema_of(t.shape);
        if (nested->is_union() != (t.kind == LOOM_UNION)) {
            throw std::invalid_argument("'" + nested->name() + "' is " +
                                        (nested->is_union() ? "a union" : "a record") +
                                        ", and its token says otherwise");
        }
        return loom::type_message(nested);
    }
    case LOOM_LIST:
        return loom::type_list(type_from(tokens, count, at, depth + 1));
    default:
        throw std::invalid_argument("a type token of kind " + std::to_string(t.kind) +
                                    ", which no Loom kind is");
    }
}

void tokens_of(const loom::TypeRef& t, std::vector<LoomTypeToken>& out) {
    switch (t.kind) {
    case loom::Kind::Message:
    case loom::Kind::Union:
        out.push_back(LoomTypeToken{static_cast<LoomKind>(t.kind),
                                    handle_of(static_cast<const SchemaPtr*>(&t.message))});
        return;
    case loom::Kind::List:
        out.push_back(LoomTypeToken{LOOM_LIST, nullptr});
        tokens_of(*t.element, out);
        return;
    case loom::Kind::Int:
    case loom::Kind::Float:
    case loom::Kind::Text:
    case loom::Kind::Bool:
    case loom::Kind::Bytes:
    case loom::Kind::Any:
        out.push_back(LoomTypeToken{static_cast<LoomKind>(t.kind), nullptr});
        return;
    }
}

/// The field `index` names, or nullptr past the end.
const loom::Field* field_at(const loom::Value& v, std::size_t index) {
    const auto& fields = v.schema().fields();
    return index < fields.size() ? &fields[index] : nullptr;
}

LoomStatus set_cell(LoomValue* value, std::size_t index, loom::Cell cell) {
    if (value == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    loom::Value& v = *value_of(value);
    const loom::Field* f = field_at(v, index);
    if (f == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    if (v.schema().is_union() && !f->carries) {
        return LOOM_ERR_KIND; // a case that carries nothing is chosen, never set
    }
    v.set(f->name, std::move(cell));
    return LOOM_OK;
}

/// The datum of field `index`, or why there is none.
LoomStatus cell_at(const LoomValue* value, std::size_t index, const loom::Cell*& out) {
    if (value == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    const loom::Value& v = *value_of(value);
    if (index >= v.field_count()) {
        return LOOM_ERR_ARGUMENT;
    }
    out = v.at(index);
    return out == nullptr ? LOOM_ERR_ABSENT : LOOM_OK;
}

LoomStatus add_cell(LoomList* list, loom::Cell cell) {
    if (list == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    list_of(list)->push_back(std::move(cell));
    return LOOM_OK;
}

LoomStatus element_at(const LoomList* list, std::size_t at, const loom::Cell*& out) {
    if (list == nullptr || at >= list_of(list)->size()) {
        return LOOM_ERR_ARGUMENT;
    }
    out = &(*list_of(list))[at];
    return LOOM_OK;
}

// One reader for a field and for an element: the cell's kind must be the one asked for.
LoomStatus read_int(const loom::Cell& c, std::int64_t* out) {
    if (!c.is(loom::Kind::Int) || out == nullptr) {
        return out == nullptr ? LOOM_ERR_ARGUMENT : LOOM_ERR_KIND;
    }
    *out = c.as_int();
    return LOOM_OK;
}
LoomStatus read_float(const loom::Cell& c, double* out) {
    if (!c.is(loom::Kind::Float) || out == nullptr) {
        return out == nullptr ? LOOM_ERR_ARGUMENT : LOOM_ERR_KIND;
    }
    *out = c.as_float();
    return LOOM_OK;
}
LoomStatus read_bool(const loom::Cell& c, std::uint32_t* out) {
    if (!c.is(loom::Kind::Bool) || out == nullptr) {
        return out == nullptr ? LOOM_ERR_ARGUMENT : LOOM_ERR_KIND;
    }
    *out = c.as_bool() ? 1u : 0u;
    return LOOM_OK;
}
LoomStatus read_text(const loom::Cell& c, const char** text, std::size_t* len) {
    if (!c.is(loom::Kind::Text) || text == nullptr || len == nullptr) {
        return (text == nullptr || len == nullptr) ? LOOM_ERR_ARGUMENT : LOOM_ERR_KIND;
    }
    const std::string& s = c.as_text();
    *text = s.data();
    *len = s.size();
    return LOOM_OK;
}
LoomStatus read_bytes(const loom::Cell& c, const std::uint8_t** data, std::size_t* len) {
    if (!c.is(loom::Kind::Bytes) || data == nullptr || len == nullptr) {
        return (data == nullptr || len == nullptr) ? LOOM_ERR_ARGUMENT : LOOM_ERR_KIND;
    }
    const loom::Bytes& b = c.as_bytes();
    *data = b.data();
    *len = b.size();
    return LOOM_OK;
}
LoomStatus read_value(const loom::Cell& c, const LoomValue** nested) {
    if (nested == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    if (!c.is(loom::Kind::Message) && !c.is(loom::Kind::Union)) {
        return LOOM_ERR_KIND;
    }
    const auto& node = c.as_message();
    if (node == nullptr) {
        return LOOM_ERR_ABSENT;
    }
    *nested = handle_of(node.get());
    return LOOM_OK;
}
LoomStatus read_list(const loom::Cell& c, const LoomList** list) {
    if (list == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    if (!c.is(loom::Kind::List)) {
        return LOOM_ERR_KIND;
    }
    *list = handle_of(&c.as_list());
    return LOOM_OK;
}

/// Loom's own vocabulary, with every shape it nests: the shapes the door finds by name.
const loom::Registry& known() {
    static const auto registry = [] {
        auto r = std::make_unique<loom::Registry>();
        const std::vector<SchemaPtr> roots = {
            loom::manifest_schema(loom::kManifestOldest),
            loom::manifest_schema(loom::kManifestVersion),
            loom::creation_schema(),
            loom::shape_desc_schema(),
            loom::capability_ask_schema(),
            loom::provided_desc_schema(),
            loom::lifecycle_policy_schema(),
            loom::accepted_shapes_schema(),
            loom::schema_of<loom::DescribeAccepted>(),
            loom::schema_of<loom::AskEnded>(),
            loom::schema_of<loom::DispatchRefused>(),
            loom::schema_of<loom::Ack>(),
            loom::schema_of<loom::Refused>(),
            loom::schema_of<loom::Result>(),
        };
        for (const SchemaPtr& root : roots) {
            std::vector<SchemaPtr> closure;
            loom::collect_referenced(*root, closure);
            for (const SchemaPtr& s : closure) {
                r->register_schema(s);
            }
            r->register_schema(root);
        }
        return r;
    }();
    return *registry;
}

std::vector<SchemaPtr> schemas_of(const LoomSchema* const* list, std::size_t count) {
    std::vector<SchemaPtr> out;
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (list[i] == nullptr) {
            throw std::invalid_argument("a list of shapes holds a null one, at " +
                                        std::to_string(i));
        }
        out.push_back(*schema_of(list[i]));
    }
    return out;
}

} // namespace

extern "C" {

LOOM_C_API std::uint32_t loom_c_version(void) { return LOOM_C_VERSION; }

LOOM_C_API const char* loom_status_name(LoomStatus status) {
    switch (status) {
    case LOOM_OK: return "Ok";
    case LOOM_ERR: return "Failed";
    case LOOM_ERR_ARGUMENT: return "Argument";
    case LOOM_ERR_ABSENT: return "Absent";
    case LOOM_ERR_KIND: return "Kind";
    case LOOM_ERR_SHAPE: return "Shape";
    case LOOM_ERR_CONFLICT: return "Conflict";
    case LOOM_ERR_NOT_CONFORMING: return "NotConforming";
    case LOOM_ERR_NO_MEMORY: return "NoMemory";
    case LOOM_ERR_UNKNOWN: return "Unknown";
    default: break;
    }
    const int kind = LOOM_REFUSED_BASE - status;
    if (kind > static_cast<int>(loom::ErrorKind::None) &&
        kind <= static_cast<int>(loom::ErrorKind::TooLarge)) {
        return loom::name_of(static_cast<loom::ErrorKind>(kind));
    }
    return "?";
}

// ---- schemas ------------------------------------------------------------------------------

LOOM_C_API LoomStatus loom_schema_make(LoomForm form, const char* name, std::size_t name_len,
                                       std::uint32_t version, const LoomFieldSpec* fields,
                                       std::size_t field_count, LoomSchema** out,
                                       ZenByteSink words) {
    if (out == nullptr || (field_count != 0 && fields == nullptr) ||
        (form != LOOM_FORM_RECORD && form != LOOM_FORM_UNION)) {
        return LOOM_ERR_ARGUMENT;
    }
    *out = nullptr;
    return guarded(words, [&]() -> LoomStatus {
        std::vector<loom::Field> made;
        made.reserve(field_count);
        try {
            for (std::size_t i = 0; i < field_count; ++i) {
                const LoomFieldSpec& f = fields[i];
                std::string fname(text_of(f.name, f.name_len));
                if (form == LOOM_FORM_UNION && f.carries == 0) {
                    made.push_back(loom::case_bare(std::move(fname)));
                    continue;
                }
                std::size_t at = 0;
                loom::TypeRef type = type_from(f.type, f.type_len, at, 0);
                if (at != f.type_len) {
                    throw std::invalid_argument("field '" + fname + "' has tokens past its type");
                }
                if (form == LOOM_FORM_UNION) {
                    made.push_back(loom::case_of(std::move(fname), std::move(type)));
                } else {
                    made.push_back(
                        loom::Field{std::move(fname), std::move(type), f.required != 0, true});
                }
            }
            SchemaPtr s = form == LOOM_FORM_UNION
                              ? loom::make_union(std::string(text_of(name, name_len)), version,
                                                 std::move(made))
                              : loom::make_schema(std::string(text_of(name, name_len)), version,
                                                  std::move(made));
            *out = handle_of(new SchemaPtr(std::move(s)));
            return LOOM_OK;
        } catch (const std::invalid_argument& e) {
            say(words, e.what());
            return LOOM_ERR_SHAPE;
        }
    });
}

LOOM_C_API LoomStatus loom_schema_copy(const LoomSchema* schema, LoomSchema** out) {
    if (schema == nullptr || out == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&]() -> LoomStatus {
        *out = handle_of(new SchemaPtr(*schema_of(schema)));
        return LOOM_OK;
    });
}

LOOM_C_API void loom_schema_free(LoomSchema* schema) { delete schema_of(schema); }

LOOM_C_API void loom_schema_name(const LoomSchema* schema, const char** name, std::size_t* len) {
    if (name == nullptr || len == nullptr) {
        return;
    }
    if (schema == nullptr) {
        *name = "";
        *len = 0;
        return;
    }
    const std::string& n = (*schema_of(schema))->name();
    *name = n.data();
    *len = n.size();
}

LOOM_C_API std::uint32_t loom_schema_version(const LoomSchema* schema) {
    return schema == nullptr ? 0u : (*schema_of(schema))->version();
}

LOOM_C_API LoomForm loom_schema_form(const LoomSchema* schema) {
    return schema != nullptr && (*schema_of(schema))->is_union() ? LOOM_FORM_UNION
                                                                  : LOOM_FORM_RECORD;
}

LOOM_C_API std::uint64_t loom_schema_content_id(const LoomSchema* schema) {
    return schema == nullptr ? 0u : (*schema_of(schema))->content_id();
}

LOOM_C_API std::size_t loom_schema_field_count(const LoomSchema* schema) {
    return schema == nullptr ? 0u : (*schema_of(schema))->fields().size();
}

LOOM_C_API LoomStatus loom_schema_field_index(const LoomSchema* schema, const char* name,
                                              std::size_t name_len, std::size_t* index) {
    if (schema == nullptr || index == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    const auto& fields = (*schema_of(schema))->fields();
    const std::string_view wanted = text_of(name, name_len);
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (fields[i].name == wanted) {
            *index = i;
            return LOOM_OK;
        }
    }
    return LOOM_ERR_UNKNOWN;
}

LOOM_C_API LoomStatus loom_schema_field(const LoomSchema* schema, std::size_t index,
                                        LoomFieldInfo* info) {
    if (schema == nullptr || info == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    const auto& fields = (*schema_of(schema))->fields();
    if (index >= fields.size()) {
        return LOOM_ERR_ARGUMENT;
    }
    const loom::Field& f = fields[index];
    info->name = f.name.data();
    info->name_len = f.name.size();
    info->kind = static_cast<LoomKind>(f.type.kind);
    info->shape = f.type.message != nullptr ? handle_of(&f.type.message) : nullptr;
    info->required = f.required ? 1u : 0u;
    info->carries = f.carries ? 1u : 0u;
    return LOOM_OK;
}

LOOM_C_API LoomStatus loom_schema_field_type(const LoomSchema* schema, std::size_t index,
                                             LoomTypeToken* tokens, std::size_t capacity,
                                             std::size_t* count) {
    if (schema == nullptr || count == nullptr || (capacity != 0 && tokens == nullptr)) {
        return LOOM_ERR_ARGUMENT;
    }
    const auto& fields = (*schema_of(schema))->fields();
    if (index >= fields.size()) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&]() -> LoomStatus {
        std::vector<LoomTypeToken> all;
        if (fields[index].carries) {
            tokens_of(fields[index].type, all);
        }
        *count = all.size();
        for (std::size_t i = 0; i < all.size() && i < capacity; ++i) {
            tokens[i] = all[i];
        }
        return LOOM_OK;
    });
}

LOOM_C_API std::uint32_t loom_schema_same_identity(const LoomSchema* a, const LoomSchema* b) {
    if (a == nullptr || b == nullptr) {
        return 0u;
    }
    return loom::same_identity(**schema_of(a), **schema_of(b)) ? 1u : 0u;
}

LOOM_C_API LoomStatus loom_known_schema(const char* name, std::size_t name_len,
                                        std::uint32_t version, LoomSchema** out) {
    if (out == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    *out = nullptr;
    return guarded([&]() -> LoomStatus {
        SchemaPtr s = known().lookup(text_of(name, name_len), version);
        if (s == nullptr) {
            return LOOM_ERR_UNKNOWN;
        }
        *out = handle_of(new SchemaPtr(std::move(s)));
        return LOOM_OK;
    });
}

// ---- registries ---------------------------------------------------------------------------

LOOM_C_API LoomStatus loom_registry_new(LoomRegistry** out) {
    if (out == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&]() -> LoomStatus {
        *out = reinterpret_cast<LoomRegistry*>(new loom::Registry());
        return LOOM_OK;
    });
}

LOOM_C_API void loom_registry_free(LoomRegistry* registry) { delete registry_of(registry); }

LOOM_C_API LoomStatus loom_registry_add(LoomRegistry* registry, const LoomSchema* schema,
                                        ZenByteSink words) {
    if (registry == nullptr || schema == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded(words, [&]() -> LoomStatus {
        registry_of(registry)->register_schema(*schema_of(schema));
        return LOOM_OK;
    });
}

LOOM_C_API LoomStatus loom_registry_find(const LoomRegistry* registry, const char* name,
                                         std::size_t name_len, std::uint32_t version,
                                         LoomSchema** out) {
    if (registry == nullptr || out == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    *out = nullptr;
    return guarded([&]() -> LoomStatus {
        SchemaPtr s = registry_of(registry)->lookup(text_of(name, name_len), version);
        if (s == nullptr) {
            return LOOM_ERR_UNKNOWN;
        }
        *out = handle_of(new SchemaPtr(std::move(s)));
        return LOOM_OK;
    });
}

// ---- values -------------------------------------------------------------------------------

LOOM_C_API LoomStatus loom_value_new(const LoomSchema* schema, LoomValue** out) {
    if (schema == nullptr || out == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&]() -> LoomStatus {
        *out = handle_of(new loom::Value(*schema_of(schema)));
        return LOOM_OK;
    });
}

LOOM_C_API void loom_value_free(LoomValue* value) { delete value_of(value); }

LOOM_C_API const LoomSchema* loom_value_schema(const LoomValue* value) {
    return value == nullptr ? nullptr : handle_of(&value_of(value)->schema_ptr());
}

LOOM_C_API LoomStatus loom_value_set_int(LoomValue* value, std::size_t index, std::int64_t v) {
    return guarded([&] { return set_cell(value, index, loom::Cell::integer(v)); });
}
LOOM_C_API LoomStatus loom_value_set_float(LoomValue* value, std::size_t index, double v) {
    return guarded([&] { return set_cell(value, index, loom::Cell::real(v)); });
}
LOOM_C_API LoomStatus loom_value_set_bool(LoomValue* value, std::size_t index, std::uint32_t v) {
    return guarded([&] { return set_cell(value, index, loom::Cell::boolean(v != 0)); });
}
LOOM_C_API LoomStatus loom_value_set_text(LoomValue* value, std::size_t index, const char* text,
                                          std::size_t len) {
    if (text == nullptr && len != 0) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&] {
        return set_cell(value, index, loom::Cell::text(std::string(text_of(text, len))));
    });
}
LOOM_C_API LoomStatus loom_value_set_bytes(LoomValue* value, std::size_t index,
                                           const std::uint8_t* data, std::size_t len) {
    if (data == nullptr && len != 0) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&] {
        return set_cell(value, index,
                        loom::Cell::bytes(data == nullptr ? loom::Bytes{}
                                                          : loom::Bytes(data, data + len)));
    });
}
LOOM_C_API LoomStatus loom_value_set_value(LoomValue* value, std::size_t index,
                                           LoomValue* nested) {
    std::unique_ptr<loom::Value> taken(value_of(nested)); // taken whatever this returns
    if (taken == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    if (nested == value) {
        // A value handed as its own field would be moved into itself and then freed under the
        // caller, who still holds it. Refused, and NOT taken, so the one handle stays the
        // caller's: the door's own misuse is a status, never a use after free (DOOR-02).
        (void)taken.release();
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&] { return set_cell(value, index, loom::Cell::message(std::move(*taken))); });
}
LOOM_C_API LoomStatus loom_value_set_list(LoomValue* value, std::size_t index, LoomList* list) {
    std::unique_ptr<loom::Cell::Array> taken(list_of(list)); // taken whatever this returns
    if (taken == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&] { return set_cell(value, index, loom::Cell::list(std::move(*taken))); });
}

LOOM_C_API LoomStatus loom_value_choose(LoomValue* value, std::size_t index) {
    if (value == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&]() -> LoomStatus {
        loom::Value& v = *value_of(value);
        const loom::Field* f = field_at(v, index);
        if (f == nullptr) {
            return LOOM_ERR_ARGUMENT;
        }
        if (!v.schema().is_union() || f->carries) {
            return LOOM_ERR_KIND;
        }
        v.choose(f->name);
        return LOOM_OK;
    });
}

LOOM_C_API std::uint32_t loom_value_has(const LoomValue* value, std::size_t index) {
    if (value == nullptr) {
        return 0u;
    }
    const loom::Value& v = *value_of(value);
    if (v.schema().is_union()) {
        const std::optional<std::size_t> held = v.chosen();
        return held.has_value() && *held == index ? 1u : 0u;
    }
    return index < v.field_count() && v.at(index) != nullptr ? 1u : 0u;
}

LOOM_C_API LoomStatus loom_value_chosen(const LoomValue* value, std::size_t* index) {
    if (value == nullptr || index == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    const loom::Value& v = *value_of(value);
    if (!v.schema().is_union()) {
        return LOOM_ERR_KIND;
    }
    const std::optional<std::size_t> held = v.chosen();
    if (!held) {
        return LOOM_ERR_ABSENT;
    }
    *index = *held;
    return LOOM_OK;
}

LOOM_C_API LoomStatus loom_value_kind(const LoomValue* value, std::size_t index, LoomKind* kind) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = cell_at(value, index, c);
    if (st != LOOM_OK) {
        return st;
    }
    if (kind == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    *kind = static_cast<LoomKind>(c->kind());
    return LOOM_OK;
}

LOOM_C_API LoomStatus loom_value_int(const LoomValue* value, std::size_t index, std::int64_t* out) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = cell_at(value, index, c);
    return st != LOOM_OK ? st : read_int(*c, out);
}
LOOM_C_API LoomStatus loom_value_float(const LoomValue* value, std::size_t index, double* out) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = cell_at(value, index, c);
    return st != LOOM_OK ? st : read_float(*c, out);
}
LOOM_C_API LoomStatus loom_value_bool(const LoomValue* value, std::size_t index,
                                      std::uint32_t* out) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = cell_at(value, index, c);
    return st != LOOM_OK ? st : read_bool(*c, out);
}
LOOM_C_API LoomStatus loom_value_text(const LoomValue* value, std::size_t index,
                                      const char** text, std::size_t* len) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = cell_at(value, index, c);
    return st != LOOM_OK ? st : read_text(*c, text, len);
}
LOOM_C_API LoomStatus loom_value_bytes(const LoomValue* value, std::size_t index,
                                       const std::uint8_t** data, std::size_t* len) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = cell_at(value, index, c);
    return st != LOOM_OK ? st : read_bytes(*c, data, len);
}
LOOM_C_API LoomStatus loom_value_value(const LoomValue* value, std::size_t index,
                                       const LoomValue** nested) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = cell_at(value, index, c);
    return st != LOOM_OK ? st : read_value(*c, nested);
}
LOOM_C_API LoomStatus loom_value_list(const LoomValue* value, std::size_t index,
                                      const LoomList** list) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = cell_at(value, index, c);
    return st != LOOM_OK ? st : read_list(*c, list);
}

LOOM_C_API LoomStatus loom_list_new(LoomList** out) {
    if (out == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&]() -> LoomStatus {
        *out = handle_of(new loom::Cell::Array());
        return LOOM_OK;
    });
}

LOOM_C_API void loom_list_free(LoomList* list) { delete list_of(list); }

LOOM_C_API LoomStatus loom_list_add_int(LoomList* list, std::int64_t v) {
    return guarded([&] { return add_cell(list, loom::Cell::integer(v)); });
}
LOOM_C_API LoomStatus loom_list_add_float(LoomList* list, double v) {
    return guarded([&] { return add_cell(list, loom::Cell::real(v)); });
}
LOOM_C_API LoomStatus loom_list_add_bool(LoomList* list, std::uint32_t v) {
    return guarded([&] { return add_cell(list, loom::Cell::boolean(v != 0)); });
}
LOOM_C_API LoomStatus loom_list_add_text(LoomList* list, const char* text, std::size_t len) {
    if (text == nullptr && len != 0) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&] { return add_cell(list, loom::Cell::text(std::string(text_of(text, len)))); });
}
LOOM_C_API LoomStatus loom_list_add_bytes(LoomList* list, const std::uint8_t* data,
                                          std::size_t len) {
    if (data == nullptr && len != 0) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&] {
        return add_cell(list, loom::Cell::bytes(data == nullptr ? loom::Bytes{}
                                                           : loom::Bytes(data, data + len)));
    });
}
LOOM_C_API LoomStatus loom_list_add_value(LoomList* list, LoomValue* nested) {
    std::unique_ptr<loom::Value> taken(value_of(nested));
    if (taken == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&] { return add_cell(list, loom::Cell::message(std::move(*taken))); });
}
LOOM_C_API LoomStatus loom_list_add_list(LoomList* list, LoomList* inner) {
    std::unique_ptr<loom::Cell::Array> taken(list_of(inner));
    if (taken == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    if (inner == list) {
        // A list appended to itself: the same misuse as a value set as its own field, refused
        // and not taken, so the caller keeps its one handle (DOOR-02).
        (void)taken.release();
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&] { return add_cell(list, loom::Cell::list(std::move(*taken))); });
}

LOOM_C_API std::size_t loom_list_len(const LoomList* list) {
    return list == nullptr ? 0u : list_of(list)->size();
}
LOOM_C_API LoomStatus loom_list_kind(const LoomList* list, std::size_t at, LoomKind* kind) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = element_at(list, at, c);
    if (st != LOOM_OK) {
        return st;
    }
    if (kind == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    *kind = static_cast<LoomKind>(c->kind());
    return LOOM_OK;
}
LOOM_C_API LoomStatus loom_list_int(const LoomList* list, std::size_t at, std::int64_t* out) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = element_at(list, at, c);
    return st != LOOM_OK ? st : read_int(*c, out);
}
LOOM_C_API LoomStatus loom_list_float(const LoomList* list, std::size_t at, double* out) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = element_at(list, at, c);
    return st != LOOM_OK ? st : read_float(*c, out);
}
LOOM_C_API LoomStatus loom_list_bool(const LoomList* list, std::size_t at, std::uint32_t* out) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = element_at(list, at, c);
    return st != LOOM_OK ? st : read_bool(*c, out);
}
LOOM_C_API LoomStatus loom_list_text(const LoomList* list, std::size_t at, const char** text,
                                     std::size_t* len) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = element_at(list, at, c);
    return st != LOOM_OK ? st : read_text(*c, text, len);
}
LOOM_C_API LoomStatus loom_list_bytes(const LoomList* list, std::size_t at,
                                      const std::uint8_t** data, std::size_t* len) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = element_at(list, at, c);
    return st != LOOM_OK ? st : read_bytes(*c, data, len);
}
LOOM_C_API LoomStatus loom_list_value(const LoomList* list, std::size_t at,
                                      const LoomValue** nested) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = element_at(list, at, c);
    return st != LOOM_OK ? st : read_value(*c, nested);
}
LOOM_C_API LoomStatus loom_list_list(const LoomList* list, std::size_t at,
                                     const LoomList** inner) {
    const loom::Cell* c = nullptr;
    const LoomStatus st = element_at(list, at, c);
    return st != LOOM_OK ? st : read_list(*c, inner);
}

// ---- bytes, claims and the gate -------------------------------------------------------------

LOOM_C_API LoomStatus loom_serialize(const LoomValue* value, ZenByteSink sink, ZenByteSink words) {
    if (value == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded(words, [&]() -> LoomStatus {
        std::string bytes;
        try {
            bytes = loom::serialize(*value_of(value));
        } catch (const std::invalid_argument& e) {
            say(words, e.what());
            return LOOM_ERR_NOT_CONFORMING;
        }
        write_bytes(sink, bytes);
        return LOOM_OK;
    });
}

LOOM_C_API LoomStatus loom_serialize_json(const LoomValue* value, ZenByteSink sink,
                                          ZenByteSink words) {
    if (value == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded(words, [&]() -> LoomStatus {
        write_bytes(sink, loom::compat::serialize(*value_of(value)));
        return LOOM_OK;
    });
}

LOOM_C_API LoomStatus loom_parse(const std::uint8_t* bytes, std::size_t len, LoomUnverified** out) {
    if (out == nullptr || (bytes == nullptr && len != 0)) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&]() -> LoomStatus {
        const std::string_view view(reinterpret_cast<const char*>(bytes), bytes == nullptr ? 0 : len);
        *out = reinterpret_cast<LoomUnverified*>(new loom::Unverified(loom::parse(view)));
        return LOOM_OK;
    });
}

LOOM_C_API LoomStatus loom_parse_json(const char* text, std::size_t len, LoomUnverified** out) {
    if (out == nullptr || (text == nullptr && len != 0)) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded([&]() -> LoomStatus {
        *out = reinterpret_cast<LoomUnverified*>(
            new loom::Unverified(loom::compat::parse(text_of(text, len))));
        return LOOM_OK;
    });
}

LOOM_C_API void loom_unverified_free(LoomUnverified* claim) { delete claim_of(claim); }

LOOM_C_API std::uint32_t loom_unverified_well_formed(const LoomUnverified* claim) {
    return claim != nullptr && claim_of(claim)->well_formed() ? 1u : 0u;
}

LOOM_C_API void loom_unverified_claim(const LoomUnverified* claim, const char** name,
                                      std::size_t* name_len, std::uint32_t* version) {
    static const std::string none;
    const std::string& n = claim == nullptr ? none : claim_of(claim)->claimed_name();
    if (name != nullptr && name_len != nullptr) {
        *name = n.data();
        *name_len = n.size();
    }
    if (version != nullptr) {
        *version = claim == nullptr ? 0u : claim_of(claim)->claimed_version();
    }
}

LOOM_C_API LoomStatus loom_admit(const LoomUnverified* claim, const LoomSchema* door,
                                 const LoomRegistry* open, LoomValue** out, ZenByteSink words) {
    if (claim == nullptr || door == nullptr || out == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    *out = nullptr;
    return guarded(words, [&] {
        return admission_out(open == nullptr
                                 ? loom::admit(*claim_of(claim), *schema_of(door))
                                 : loom::admit(*claim_of(claim), *schema_of(door), *registry_of(open)),
                             out, words);
    });
}

LOOM_C_API LoomStatus loom_admit_known(const LoomUnverified* claim, const LoomRegistry* registry,
                                       LoomValue** out, ZenByteSink words) {
    if (claim == nullptr || registry == nullptr || out == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    *out = nullptr;
    return guarded(words, [&] {
        return admission_out(loom::admit(*claim_of(claim), *registry_of(registry)), out, words);
    });
}

LOOM_C_API LoomStatus loom_admit_value(LoomValue* candidate, const LoomSchema* door,
                                       const LoomRegistry* open, LoomValue** out,
                                       ZenByteSink words) {
    std::unique_ptr<loom::Value> taken(value_of(candidate)); // taken whatever this returns
    if (out != nullptr) {
        *out = nullptr;
    }
    if (taken == nullptr || door == nullptr || out == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    return guarded(words, [&] {
        loom::Value v = std::move(*taken);
        return admission_out(open == nullptr
                                 ? loom::admit(std::move(v), **schema_of(door))
                                 : loom::admit(std::move(v), **schema_of(door), *registry_of(open)),
                             out, words);
    });
}

// ---- what a loaded weave describes ------------------------------------------------------------

LOOM_C_API std::uint32_t loom_manifest_version(void) { return loom::kManifestVersion; }
LOOM_C_API std::uint32_t loom_manifest_oldest(void) { return loom::kManifestOldest; }

LOOM_C_API LoomStatus loom_manifest_make(const LoomSchema* const* accepted,
                                         std::size_t accepted_count, const LoomSchema* state,
                                         const LoomValue* requests,
                                         const LoomSchema* const* emitted,
                                         std::size_t emitted_count,
                                         const LoomSchema* const* provided_inputs,
                                         const LoomSchema* const* provided_outputs,
                                         std::size_t provided_count, std::uint32_t version,
                                         LoomValue** out, ZenByteSink words) {
    if (out == nullptr || state == nullptr || (accepted_count != 0 && accepted == nullptr) ||
        (emitted_count != 0 && emitted == nullptr) ||
        (provided_count != 0 && (provided_inputs == nullptr || provided_outputs == nullptr))) {
        return LOOM_ERR_ARGUMENT;
    }
    *out = nullptr;
    if (loom::manifest_schema(version) == nullptr ||
        (provided_count != 0 && version < loom::kManifestVersion)) {
        say(words, "zen.Manifest version " + std::to_string(version) +
                       (loom::manifest_schema(version) == nullptr
                            ? " is not one this library writes"
                            : " has no section for provided functions"));
        return LOOM_ERR_ARGUMENT;
    }
    return guarded(words, [&]() -> LoomStatus {
        const std::vector<SchemaPtr> acc = schemas_of(accepted, accepted_count);
        const std::vector<SchemaPtr> emits = schemas_of(emitted, emitted_count);
        const std::vector<SchemaPtr> ins = schemas_of(provided_inputs, provided_count);
        const std::vector<SchemaPtr> outs = schemas_of(provided_outputs, provided_count);
        std::vector<loom::ProvidedShapes> provides;
        provides.reserve(provided_count);
        for (std::size_t i = 0; i < provided_count; ++i) {
            provides.push_back(loom::ProvidedShapes{ins[i], outs[i]});
        }
        std::optional<loom::CapabilityAsk> ask;
        if (requests != nullptr) {
            // Read through the gate, as any value the door is handed to describe.
            loom::Admission a = loom::admit(loom::Value(*value_of(requests)),
                                            *loom::capability_ask_schema());
            if (!a.ok()) {
                say(words, "the ask is no zen.CapabilityAsk: " + a.first_error().message());
                return refusal_status(a.first_error().kind);
            }
            ask = loom::decode_capability_ask(a.value());
        }
        loom::Value m = loom::encode_manifest(acc, **schema_of(state), ask ? &*ask : nullptr,
                                              nullptr, &emits, &provides, version);
        *out = handle_of(new loom::Value(std::move(m)));
        return LOOM_OK;
    });
}

LOOM_C_API LoomStatus loom_creation_make(const LoomSchema* shape, LoomValue** out) {
    if (shape == nullptr || out == nullptr) {
        return LOOM_ERR_ARGUMENT;
    }
    *out = nullptr;
    return guarded([&]() -> LoomStatus {
        *out = handle_of(new loom::Value(loom::encode_creation(**schema_of(shape))));
        return LOOM_OK;
    });
}

LOOM_C_API LoomStatus loom_accepted_shapes_make(const LoomSchema* const* accepted,
                                                std::size_t count, LoomValue** out) {
    if (out == nullptr || (count != 0 && accepted == nullptr)) {
        return LOOM_ERR_ARGUMENT;
    }
    *out = nullptr;
    return guarded([&]() -> LoomStatus {
        *out = handle_of(new loom::Value(loom::encode_accepted_shapes(schemas_of(accepted, count))));
        return LOOM_OK;
    });
}

} // extern "C"
