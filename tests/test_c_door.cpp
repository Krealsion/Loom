// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The C door (include/zen/c/loom.h), reached only through its C functions, against the core this
// binary links: what the door makes is compared with what the core makes for the same
// declaration, byte for byte and content id for content id, since the door's whole promise is
// that it is the core's own code and no second implementation (DOOR-01, DOOR-02).

#include <doctest.h>

#include <zen/c/loom.h>
#include <zen/kernel/schema_codec.hpp>
#include <zen/serialize.hpp>
#include <zen/weave/ask_ended.hpp>
#include <zen/weave/describe.hpp>
#include <zen/weave/shape.hpp>

#include <cstdint>
#include <cstring>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

struct Ping {
    std::int64_t seq = 0;
    ZEN_SHAPE(Ping, 1, ZEN_FIELD(seq));
};
struct Mark {
    std::int64_t at = 0;
    std::optional<std::string> label;
    ZEN_SHAPE(Mark, 1, ZEN_FIELD(at), ZEN_FIELD(label));
};
struct Moved {
    double dx = 0;
    ZEN_SHAPE(Moved, 1, ZEN_FIELD(dx));
};
struct Step {
    std::variant<Moved, std::monostate> is;
    ZEN_UNION(Step, 1, is, "moved", "stopped");
};
// Every kind a field can hold, nested and listed.
struct Everything {
    std::int64_t i = 0;
    double f = 0;
    std::string t;
    bool b = false;
    loom::Bytes raw;
    Mark mark;
    std::vector<std::vector<std::int64_t>> grid;
    std::vector<Mark> marks;
    Step step;
    std::optional<std::string> note;
    ZEN_SHAPE(Everything, 1, ZEN_FIELDS(i, f, t, b, raw, mark, grid, marks, step, note));
};

struct Flag {
    bool on = false;
    ZEN_SHAPE(Flag, 1, ZEN_FIELD(on));
};

/// A sink collecting what is written to it.
struct Collected {
    std::string bytes;
    ZenByteSink sink() { return ZenByteSink{this, &collect}; }
    static void collect(void* ctx, const std::uint8_t* data, std::size_t len) {
        static_cast<Collected*>(ctx)->bytes.append(reinterpret_cast<const char*>(data), len);
    }
};

const ZenByteSink kNoWords{nullptr, nullptr};

LoomSchema* make_record(std::string_view name, std::uint32_t version,
                        const std::vector<LoomFieldSpec>& fields) {
    LoomSchema* out = nullptr;
    Collected words;
    const LoomStatus st = loom_schema_make(LOOM_FORM_RECORD, name.data(), name.size(), version,
                                           fields.data(), fields.size(), &out, words.sink());
    REQUIRE_MESSAGE(st == LOOM_OK, words.bytes);
    return out;
}

LoomFieldSpec field(const char* name, const std::vector<LoomTypeToken>& type,
                    std::uint32_t required = 1) {
    return LoomFieldSpec{name, std::strlen(name), type.data(), type.size(), required, 1};
}

/// Everything's shape, made through the door as a binding derives one: its components first.
struct DoorShapes {
    LoomSchema* mark = nullptr;
    LoomSchema* moved = nullptr;
    LoomSchema* step = nullptr;
    LoomSchema* everything = nullptr;

    DoorShapes() {
        const std::vector<LoomTypeToken> int_t{{LOOM_INT, nullptr}};
        const std::vector<LoomTypeToken> text_t{{LOOM_TEXT, nullptr}};
        const std::vector<LoomTypeToken> float_t{{LOOM_FLOAT, nullptr}};
        mark = make_record("Mark", 1, {field("at", int_t), field("label", text_t, 0)});
        moved = make_record("Moved", 1, {field("dx", float_t)});
        const std::vector<LoomTypeToken> moved_t{{LOOM_MESSAGE, moved}};
        const std::vector<LoomFieldSpec> cases{
            LoomFieldSpec{"moved", 5, moved_t.data(), moved_t.size(), 1, 1},
            LoomFieldSpec{"stopped", 7, nullptr, 0, 1, 0}};
        Collected words;
        REQUIRE(loom_schema_make(LOOM_FORM_UNION, "Step", 4, 1, cases.data(), cases.size(), &step,
                                 words.sink()) == LOOM_OK);
        const std::vector<LoomTypeToken> bool_t{{LOOM_BOOL, nullptr}};
        const std::vector<LoomTypeToken> bytes_t{{LOOM_BYTES, nullptr}};
        const std::vector<LoomTypeToken> mark_t{{LOOM_MESSAGE, mark}};
        const std::vector<LoomTypeToken> grid_t{
            {LOOM_LIST, nullptr}, {LOOM_LIST, nullptr}, {LOOM_INT, nullptr}};
        const std::vector<LoomTypeToken> marks_t{{LOOM_LIST, nullptr},
                                                 {LOOM_MESSAGE, mark}};
        const std::vector<LoomTypeToken> step_t{{LOOM_UNION, step}};
        everything = make_record(
            "Everything", 1,
            {field("i", int_t), field("f", float_t), field("t", text_t), field("b", bool_t),
             field("raw", bytes_t), field("mark", mark_t), field("grid", grid_t),
             field("marks", marks_t), field("step", step_t), field("note", text_t, 0)});
    }
    ~DoorShapes() {
        loom_schema_free(everything);
        loom_schema_free(step);
        loom_schema_free(moved);
        loom_schema_free(mark);
    }
    DoorShapes(const DoorShapes&) = delete;
    DoorShapes& operator=(const DoorShapes&) = delete;
};

LoomValue* door_mark(const DoorShapes& s, std::int64_t at, const char* label) {
    LoomValue* m = nullptr;
    REQUIRE(loom_value_new(s.mark, &m) == LOOM_OK);
    REQUIRE(loom_value_set_int(m, 0, at) == LOOM_OK);
    if (label != nullptr) {
        REQUIRE(loom_value_set_text(m, 1, label, std::strlen(label)) == LOOM_OK);
    }
    return m;
}

/// The value `cpp_everything()` holds, built through the door.
LoomValue* door_everything(const DoorShapes& s) {
    LoomValue* v = nullptr;
    REQUIRE(loom_value_new(s.everything, &v) == LOOM_OK);
    REQUIRE(loom_value_set_int(v, 0, -42) == LOOM_OK);
    REQUIRE(loom_value_set_float(v, 1, 2.5) == LOOM_OK);
    REQUIRE(loom_value_set_text(v, 2, "h\0i", 3) == LOOM_OK); // a NUL inside text crosses whole
    REQUIRE(loom_value_set_bool(v, 3, 1) == LOOM_OK);
    const std::uint8_t raw[] = {0, 255, 7};
    REQUIRE(loom_value_set_bytes(v, 4, raw, sizeof raw) == LOOM_OK);
    REQUIRE(loom_value_set_value(v, 5, door_mark(s, 7, "seven")) == LOOM_OK);
    LoomList* grid = nullptr;
    REQUIRE(loom_list_new(&grid) == LOOM_OK);
    for (int row = 0; row < 2; ++row) {
        LoomList* r = nullptr;
        REQUIRE(loom_list_new(&r) == LOOM_OK);
        for (int col = 0; col < 3; ++col) {
            REQUIRE(loom_list_add_int(r, row * 10 + col) == LOOM_OK);
        }
        REQUIRE(loom_list_add_list(grid, r) == LOOM_OK);
    }
    REQUIRE(loom_value_set_list(v, 6, grid) == LOOM_OK);
    LoomList* marks = nullptr;
    REQUIRE(loom_list_new(&marks) == LOOM_OK);
    REQUIRE(loom_list_add_value(marks, door_mark(s, 1, nullptr)) == LOOM_OK);
    REQUIRE(loom_list_add_value(marks, door_mark(s, 2, "two")) == LOOM_OK);
    REQUIRE(loom_value_set_list(v, 7, marks) == LOOM_OK);
    LoomValue* step = nullptr;
    REQUIRE(loom_value_new(s.step, &step) == LOOM_OK);
    REQUIRE(loom_value_choose(step, 1) == LOOM_OK);
    REQUIRE(loom_value_set_value(v, 8, step) == LOOM_OK);
    return v;
}

Everything cpp_everything() {
    Everything e;
    e.i = -42;
    e.f = 2.5;
    e.t = std::string("h\0i", 3);
    e.b = true;
    e.raw = {0, 255, 7};
    e.mark = Mark{7, "seven"};
    e.grid = {{0, 1, 2}, {10, 11, 12}};
    e.marks = {Mark{1, std::nullopt}, Mark{2, "two"}};
    e.step.is = std::monostate{};
    return e;
}

std::string door_bytes(const LoomValue* v) {
    Collected out;
    Collected words;
    REQUIRE_MESSAGE(loom_serialize(v, out.sink(), words.sink()) == LOOM_OK, words.bytes);
    return out.bytes;
}

/// Admit `bytes` at `door` through the door, returning the status and the words.
LoomStatus door_admit(const std::string& bytes, const LoomSchema* door, std::string* words_out,
                      LoomValue** value_out = nullptr) {
    LoomUnverified* u = nullptr;
    REQUIRE(loom_parse(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size(), &u) ==
            LOOM_OK);
    LoomValue* v = nullptr;
    Collected words;
    const LoomStatus st = loom_admit(u, door, nullptr, &v, words.sink());
    loom_unverified_free(u);
    if (words_out != nullptr) {
        *words_out = words.bytes;
    }
    if (st == LOOM_OK) {
        CHECK(v != nullptr);
    } else {
        CHECK(v == nullptr); // a refusal hands back no value
    }
    if (value_out != nullptr) {
        *value_out = v;
    } else {
        loom_value_free(v);
    }
    return st;
}

std::string_view text(const char* data, std::size_t len) { return std::string_view(data, len); }

} // namespace

TEST_SUITE("c_door") {

TEST_CASE("a shape made through the C door has the content id its C++ definition derives") {
    DoorShapes s;
    CHECK(loom_schema_content_id(s.mark) == loom::schema_of<Mark>()->content_id());
    CHECK(loom_schema_content_id(s.step) == loom::schema_of<Step>()->content_id());
    CHECK(loom_schema_content_id(s.everything) == loom::schema_of<Everything>()->content_id());
    CHECK(loom_schema_form(s.step) == LOOM_FORM_UNION);
    const char* name = nullptr;
    std::size_t len = 0;
    loom_schema_name(s.everything, &name, &len);
    CHECK(text(name, len) == "Everything");
    CHECK(loom_schema_version(s.everything) == 1);
    CHECK(loom_schema_field_count(s.everything) == 10);
}

TEST_CASE("a shape reads back through the C door field by field, a list's element by its tokens") {
    DoorShapes s;
    std::size_t at = 0;
    REQUIRE(loom_schema_field_index(s.everything, "marks", 5, &at) == LOOM_OK);
    CHECK(at == 7);
    CHECK(loom_schema_field_index(s.everything, "nope", 4, &at) == LOOM_ERR_UNKNOWN);
    LoomFieldInfo info{};
    REQUIRE(loom_schema_field(s.everything, 9, &info) == LOOM_OK);
    CHECK(text(info.name, info.name_len) == "note");
    CHECK(info.kind == LOOM_TEXT);
    CHECK(info.required == 0);
    REQUIRE(loom_schema_field(s.everything, 5, &info) == LOOM_OK);
    CHECK(info.kind == LOOM_MESSAGE);
    CHECK(loom_schema_same_identity(info.shape, s.mark) == 1);
    LoomTypeToken tokens[2]{};
    std::size_t count = 0;
    REQUIRE(loom_schema_field_type(s.everything, 6, tokens, 2, &count) == LOOM_OK);
    CHECK(count == 3); // the array was short: the count says to ask again
    LoomTypeToken whole[3]{};
    REQUIRE(loom_schema_field_type(s.everything, 6, whole, 3, &count) == LOOM_OK);
    CHECK(whole[0].kind == LOOM_LIST);
    CHECK(whole[1].kind == LOOM_LIST);
    CHECK(whole[2].kind == LOOM_INT);
    REQUIRE(loom_schema_field(s.step, 1, &info) == LOOM_OK);
    CHECK(info.carries == 0);
    CHECK(loom_schema_field(s.everything, 10, &info) == LOOM_ERR_ARGUMENT);
}

TEST_CASE("a shape the core refuses to make is refused through the C door with its words") {
    const std::vector<LoomTypeToken> int_t{{LOOM_INT, nullptr}};
    const std::vector<LoomFieldSpec> twice{field("x", int_t), field("x", int_t)};
    LoomSchema* out = nullptr;
    Collected words;
    CHECK(loom_schema_make(LOOM_FORM_RECORD, "Twice", 5, 1, twice.data(), twice.size(), &out,
                           words.sink()) == LOOM_ERR_SHAPE);
    CHECK(out == nullptr);
    CHECK_FALSE(words.bytes.empty());
    CHECK(loom_schema_make(LOOM_FORM_UNION, "Empty", 5, 1, nullptr, 0, &out, kNoWords) ==
          LOOM_ERR_SHAPE);
    DoorShapes s;
    // A record named by a union's token: the token says what the shape is, and it is not.
    const std::vector<LoomTypeToken> lie{{LOOM_UNION, s.mark}};
    const std::vector<LoomFieldSpec> lying{field("m", lie)};
    CHECK(loom_schema_make(LOOM_FORM_RECORD, "Lie", 3, 1, lying.data(), lying.size(), &out,
                           kNoWords) == LOOM_ERR_SHAPE);
    const std::vector<LoomTypeToken> unfinished{{LOOM_LIST, nullptr}};
    const std::vector<LoomFieldSpec> open_list{field("l", unfinished)};
    CHECK(loom_schema_make(LOOM_FORM_RECORD, "Open", 4, 1, open_list.data(), open_list.size(),
                           &out, kNoWords) == LOOM_ERR_SHAPE);
}

TEST_CASE("a value built through the C door serializes to the core's bytes for the same value") {
    DoorShapes s;
    LoomValue* v = door_everything(s);
    CHECK(door_bytes(v) == loom::serialize(loom::to_value(cpp_everything())));
    Collected json;
    REQUIRE(loom_serialize_json(v, json.sink(), kNoWords) == LOOM_OK);
    CHECK(json.bytes == loom::compat::serialize(loom::to_value(cpp_everything())));
    loom_value_free(v);
}

TEST_CASE("the core's bytes admit through the C door and read back, nested and listed") {
    DoorShapes s;
    const std::string bytes = loom::serialize(loom::to_value(cpp_everything()));
    LoomUnverified* u = nullptr;
    REQUIRE(loom_parse(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size(), &u) ==
            LOOM_OK);
    CHECK(loom_unverified_well_formed(u) == 1);
    const char* claimed = nullptr;
    std::size_t claimed_len = 0;
    std::uint32_t claimed_version = 0;
    loom_unverified_claim(u, &claimed, &claimed_len, &claimed_version);
    CHECK(text(claimed, claimed_len) == "Everything");
    CHECK(claimed_version == 1);
    LoomValue* v = nullptr;
    REQUIRE(loom_admit(u, s.everything, nullptr, &v, kNoWords) == LOOM_OK);
    loom_unverified_free(u); // the admitted value owes the claim nothing

    std::int64_t i = 0;
    REQUIRE(loom_value_int(v, 0, &i) == LOOM_OK);
    CHECK(i == -42);
    double f = 0;
    REQUIRE(loom_value_float(v, 1, &f) == LOOM_OK);
    CHECK(f == 2.5);
    const char* t = nullptr;
    std::size_t tl = 0;
    REQUIRE(loom_value_text(v, 2, &t, &tl) == LOOM_OK);
    CHECK(text(t, tl) == std::string_view("h\0i", 3));
    std::uint32_t b = 0;
    REQUIRE(loom_value_bool(v, 3, &b) == LOOM_OK);
    CHECK(b == 1);
    const std::uint8_t* raw = nullptr;
    std::size_t rl = 0;
    REQUIRE(loom_value_bytes(v, 4, &raw, &rl) == LOOM_OK);
    REQUIRE(rl == 3);
    CHECK(raw[1] == 255);
    const LoomValue* mark = nullptr;
    REQUIRE(loom_value_value(v, 5, &mark) == LOOM_OK);
    CHECK(loom_schema_same_identity(loom_value_schema(mark), s.mark) == 1);
    REQUIRE(loom_value_text(mark, 1, &t, &tl) == LOOM_OK);
    CHECK(text(t, tl) == "seven");
    const LoomList* grid = nullptr;
    REQUIRE(loom_value_list(v, 6, &grid) == LOOM_OK);
    REQUIRE(loom_list_len(grid) == 2);
    const LoomList* row = nullptr;
    REQUIRE(loom_list_list(grid, 1, &row) == LOOM_OK);
    REQUIRE(loom_list_int(row, 2, &i) == LOOM_OK);
    CHECK(i == 12);
    const LoomList* marks = nullptr;
    REQUIRE(loom_value_list(v, 7, &marks) == LOOM_OK);
    const LoomValue* first = nullptr;
    REQUIRE(loom_list_value(marks, 0, &first) == LOOM_OK);
    CHECK(loom_value_has(first, 1) == 0); // the optional label is absent, and says so
    CHECK(loom_value_text(first, 1, &t, &tl) == LOOM_ERR_ABSENT);
    const LoomValue* step = nullptr;
    REQUIRE(loom_value_value(v, 8, &step) == LOOM_OK);
    std::size_t held = 9;
    REQUIRE(loom_value_chosen(step, &held) == LOOM_OK);
    CHECK(held == 1);
    CHECK(loom_value_has(step, 1) == 1);
    CHECK(loom_value_has(v, 9) == 0);
    loom_value_free(v);
}

TEST_CASE("a field read as another kind, past the end or with nothing in it says which") {
    DoorShapes s;
    LoomValue* v = door_everything(s);
    double f = 0;
    CHECK(loom_value_float(v, 0, &f) == LOOM_ERR_KIND);
    std::int64_t i = 0;
    CHECK(loom_value_int(v, 10, &i) == LOOM_ERR_ARGUMENT);
    CHECK(loom_value_int(v, 9, &i) == LOOM_ERR_ABSENT);
    CHECK(loom_value_int(nullptr, 0, &i) == LOOM_ERR_ARGUMENT);
    CHECK(loom_value_set_int(v, 10, 1) == LOOM_ERR_ARGUMENT);
    CHECK(loom_value_choose(v, 0) == LOOM_ERR_KIND); // a record has no case to choose
    LoomValue* step = nullptr;
    REQUIRE(loom_value_new(s.step, &step) == LOOM_OK);
    CHECK(loom_value_set_int(step, 1, 1) == LOOM_ERR_KIND); // a bare case is chosen, never set
    CHECK(loom_value_choose(step, 0) == LOOM_ERR_KIND);     // a carrying case is set
    std::size_t held = 0;
    CHECK(loom_value_chosen(step, &held) == LOOM_ERR_ABSENT);
    CHECK(loom_value_chosen(v, &held) == LOOM_ERR_KIND);
    const LoomList* grid = nullptr;
    REQUIRE(loom_value_list(v, 6, &grid) == LOOM_OK);
    CHECK(loom_list_int(grid, 0, &i) == LOOM_ERR_KIND);
    CHECK(loom_list_int(grid, 2, &i) == LOOM_ERR_ARGUMENT);
    CHECK(loom_value_set_value(v, 5, nullptr) == LOOM_ERR_ARGUMENT);
    loom_value_free(step);
    loom_value_free(v);
}

TEST_CASE("the door's own misuse is a status, not a read through a null pointer or a value freed "
          "under its caller") {
    // Each of these crashed before the guards that answer them: a null type pointer was read as
    // tokens (an access violation in type_from), and a value or list handed as its own field was
    // moved into itself and then freed under the caller (a use after free the sanitizer caught).
    // The door's own misuse has statuses of its own, apart from the gate's (DOOR-02).
    const std::vector<LoomTypeToken> int_t{{LOOM_INT, nullptr}};

    // A field that says it carries one token but gives a null pointer for it.
    LoomSchema* out = nullptr;
    LoomFieldSpec null_type{"x", 1, nullptr, 1, 1, 1};
    CHECK(loom_schema_make(LOOM_FORM_RECORD, "NullType", 8, 1, &null_type, 1, &out, kNoWords) ==
          LOOM_ERR_SHAPE);
    CHECK(out == nullptr);

    // A value set as its own field, and a list added to itself: refused, not taken, and the one
    // handle stays the caller's, usable afterward.
    LoomSchema* node = nullptr;
    const std::vector<LoomTypeToken> any_t{{LOOM_ANY, nullptr}};
    const std::vector<LoomFieldSpec> node_fields{field("next", any_t, 0)};
    REQUIRE(loom_schema_make(LOOM_FORM_RECORD, "Node", 4, 1, node_fields.data(),
                             node_fields.size(), &node, kNoWords) == LOOM_OK);
    LoomValue* v = nullptr;
    REQUIRE(loom_value_new(node, &v) == LOOM_OK);
    CHECK(loom_value_set_value(v, 0, v) == LOOM_ERR_ARGUMENT);
    std::size_t count = 0; // the value is still the caller's, so its shape still reads back
    CHECK(loom_schema_field_count(loom_value_schema(v)) == 1);
    loom_value_free(v);
    loom_schema_free(node);

    LoomList* l = nullptr;
    REQUIRE(loom_list_new(&l) == LOOM_OK);
    REQUIRE(loom_list_add_int(l, 5) == LOOM_OK);
    CHECK(loom_list_add_list(l, l) == LOOM_ERR_ARGUMENT);
    CHECK(loom_list_len(l) == 1); // still the caller's, with the one element it held
    loom_list_free(l);
    (void)count;
}

TEST_CASE("a value that does not conform has no bytes through the C door") {
    DoorShapes s;
    LoomValue* v = nullptr;
    REQUIRE(loom_value_new(s.mark, &v) == LOOM_OK);
    REQUIRE(loom_value_set_text(v, 0, "x", 1) == LOOM_OK); // `at` is an Int
    Collected out;
    Collected words;
    CHECK(loom_serialize(v, out.sink(), words.sink()) == LOOM_ERR_NOT_CONFORMING);
    CHECK(out.bytes.empty());
    CHECK_FALSE(words.bytes.empty());
    LoomValue* admitted = nullptr;
    CHECK(loom_admit_value(v, s.mark, nullptr, &admitted, kNoWords) ==
          LOOM_REFUSED_TYPE_MISMATCH);
    CHECK(admitted == nullptr);
}

TEST_CASE("each reason the gate refuses for arrives through the C door as a status of its own") {
    DoorShapes s;
    std::set<LoomStatus> seen;
    std::string words;
    const auto refused = [&](LoomStatus st, LoomStatus expected) {
        CHECK(st == expected);
        CHECK(std::string(loom_status_name(st)) != "?");
        CHECK_FALSE(words.empty()); // the gate's own words come with it
        seen.insert(st);
    };

    const std::string ping = loom::serialize(loom::to_value(Ping{7}));
    refused(door_admit(ping, s.mark, &words), LOOM_REFUSED_SCHEMA_MISMATCH);
    refused(door_admit("not a zen envelope", s.mark, &words), LOOM_REFUSED_MALFORMED_BYTES);

    // A Mark with no `at`: the native form is positional, so it is written by the core's JSON.
    LoomUnverified* u = nullptr;
    const std::string missing = R"({"zen":1,"schema":"Mark","version":1,"fields":{}})";
    REQUIRE(loom_parse_json(missing.data(), missing.size(), &u) == LOOM_OK);
    Collected w;
    LoomValue* v = nullptr;
    CHECK(loom_admit(u, s.mark, nullptr, &v, w.sink()) == LOOM_REFUSED_MISSING_FIELD);
    seen.insert(LOOM_REFUSED_MISSING_FIELD);
    loom_unverified_free(u);

    // A field holding the wrong kind, judged live: from bytes the decoder refuses it first.
    LoomValue* wrong = nullptr;
    REQUIRE(loom_value_new(s.mark, &wrong) == LOOM_OK);
    REQUIRE(loom_value_set_text(wrong, 0, "x", 1) == LOOM_OK);
    CHECK(loom_admit_value(wrong, s.mark, nullptr, &v, w.sink()) == LOOM_REFUSED_TYPE_MISMATCH);
    seen.insert(LOOM_REFUSED_TYPE_MISMATCH);

    const std::string extra =
        R"({"zen":1,"schema":"Mark","version":1,"fields":{"at":1,"ghost":2}})";
    REQUIRE(loom_parse_json(extra.data(), extra.size(), &u) == LOOM_OK);
    CHECK(loom_admit(u, s.mark, nullptr, &v, w.sink()) == LOOM_REFUSED_UNKNOWN_FIELD);
    seen.insert(LOOM_REFUSED_UNKNOWN_FIELD);
    loom_unverified_free(u);

    const std::string two = R"({"zen":1,"schema":"Step","version":1,"fields":{"moved":{"dx":1.0},"stopped":null}})";
    REQUIRE(loom_parse_json(two.data(), two.size(), &u) == LOOM_OK);
    const LoomStatus several = loom_admit(u, s.step, nullptr, &v, w.sink());
    CHECK(several == LOOM_REFUSED_SEVERAL_CASES);
    seen.insert(several);
    loom_unverified_free(u);

    // A union holding no case, judged live.
    LoomValue* step = nullptr;
    REQUIRE(loom_value_new(s.step, &step) == LOOM_OK);
    CHECK(loom_admit_value(step, s.step, nullptr, &v, w.sink()) == LOOM_REFUSED_NO_CASE);
    seen.insert(LOOM_REFUSED_NO_CASE);

    // An open field read with nothing to resolve it against.
    const std::vector<LoomTypeToken> any_t{{LOOM_ANY, nullptr}};
    LoomSchema* holder = make_record("Holder", 1, {field("held", any_t)});
    LoomValue* h = nullptr;
    REQUIRE(loom_value_new(holder, &h) == LOOM_OK);
    REQUIRE(loom_value_set_value(h, 0, door_mark(s, 1, nullptr)) == LOOM_OK);
    const std::string held = door_bytes(h);
    loom_value_free(h);
    refused(door_admit(held, holder, &words), LOOM_REFUSED_UNKNOWN_SCHEMA);
    // ...and admitted when a registry holds the shape it names.
    LoomRegistry* open = nullptr;
    REQUIRE(loom_registry_new(&open) == LOOM_OK);
    REQUIRE(loom_registry_add(open, s.mark, kNoWords) == LOOM_OK);
    REQUIRE(loom_parse(reinterpret_cast<const std::uint8_t*>(held.data()), held.size(), &u) ==
            LOOM_OK);
    CHECK(loom_admit(u, holder, open, &v, kNoWords) == LOOM_OK);
    loom_value_free(v);
    loom_unverified_free(u);
    loom_registry_free(open);
    loom_schema_free(holder);

    // A field's bytes that do not decode: the bool byte of a valid envelope made 2.
    std::string flag = loom::serialize(loom::to_value(Flag{true}));
    REQUIRE(flag.back() == '\x01');
    flag.back() = '\x02';
    const std::vector<LoomTypeToken> bool_t{{LOOM_BOOL, nullptr}};
    LoomSchema* flag_door = make_record("Flag", 1, {field("on", bool_t)});
    refused(door_admit(flag, flag_door, &words), LOOM_REFUSED_MALFORMED_FIELD);
    loom_schema_free(flag_door);

    // More cells than any decode admits, judged live.
    const std::vector<LoomTypeToken> ints_t{{LOOM_LIST, nullptr}, {LOOM_INT, nullptr}};
    LoomSchema* wide = make_record("Wide", 1, {field("xs", ints_t)});
    LoomValue* w_value = nullptr;
    REQUIRE(loom_value_new(wide, &w_value) == LOOM_OK);
    LoomList* xs = nullptr;
    REQUIRE(loom_list_new(&xs) == LOOM_OK);
    for (std::uint64_t k = 0; k <= loom::kMaxDecodedCells; ++k) {
        REQUIRE(loom_list_add_int(xs, 0) == LOOM_OK);
    }
    REQUIRE(loom_value_set_list(w_value, 0, xs) == LOOM_OK);
    CHECK(loom_admit_value(w_value, wide, nullptr, &v, w.sink()) == LOOM_REFUSED_TOO_LARGE);
    seen.insert(LOOM_REFUSED_TOO_LARGE);
    loom_schema_free(wide);

    CHECK(seen.size() == 10); // ten reasons, ten statuses: none shared
}

TEST_CASE("forged bytes into the C door are refused as a status, never a crash or a value") {
    DoorShapes s;
    const std::string good = loom::serialize(loom::to_value(cpp_everything()));
    std::size_t refused = 0;
    std::size_t admitted = 0;
    const auto probe = [&](const std::string& bytes) {
        LoomValue* v = nullptr;
        const LoomStatus st = door_admit(bytes, s.everything, nullptr, &v);
        if (st == LOOM_OK) {
            // Whatever the gate admits conforms: its bytes are canonical again.
            ++admitted;
            Collected again;
            CHECK(loom_serialize(v, again.sink(), kNoWords) == LOOM_OK);
            loom_value_free(v);
        } else {
            CHECK(st <= LOOM_REFUSED_BASE - 1); // a gate's reason, never another failure
            CHECK(st >= LOOM_REFUSED_TOO_LARGE);
            ++refused;
        }
    };
    // Every truncation of a valid envelope.
    for (std::size_t n = 0; n < good.size(); ++n) {
        probe(good.substr(0, n));
    }
    // Every byte of it flipped, each in turn.
    for (std::size_t at = 0; at < good.size(); ++at) {
        std::string forged = good;
        forged[at] = static_cast<char>(forged[at] ^ 0x5a);
        probe(forged);
    }
    // A header claiming the door's shape over another's body, and noise.
    const std::string mark = loom::serialize(loom::to_value(Mark{1, "m"}));
    probe(good.substr(0, 40) + mark.substr(std::min<std::size_t>(mark.size(), 20)));
    std::uint32_t x = 2463534242u;
    for (int round = 0; round < 256; ++round) {
        std::string noise(static_cast<std::size_t>(round), '\0');
        for (char& c : noise) {
            x ^= x << 13, x ^= x >> 17, x ^= x << 5;
            c = static_cast<char>(x & 0xff);
        }
        probe("ZN" + noise);
    }
    CHECK(refused > good.size()); // every truncation at least
    MESSAGE("forged envelopes refused: " << refused << ", admitted after a harmless flip: "
                                         << admitted);
}

TEST_CASE("the manifest, the creation and the accepted shapes made through the C door are the core's") {
    DoorShapes s;
    const LoomSchema* accepted[] = {s.everything, s.step};
    const LoomSchema* emitted[] = {s.mark};
    const LoomSchema* ins[] = {s.moved};
    const LoomSchema* outs[] = {s.mark};
    LoomValue* m = nullptr;
    Collected words;
    REQUIRE_MESSAGE(loom_manifest_make(accepted, 2, s.mark, nullptr, emitted, 1, ins, outs, 1,
                                       loom_manifest_version(), &m, words.sink()) == LOOM_OK,
                    words.bytes);
    const std::vector<loom::ProvidedShapes> provides{
        {loom::schema_of<Moved>(), loom::schema_of<Mark>()}};
    const std::vector<std::shared_ptr<const loom::Schema>> emits{loom::schema_of<Mark>()};
    CHECK(door_bytes(m) ==
          loom::serialize(loom::encode_manifest(
              {loom::schema_of<Everything>(), loom::schema_of<Step>()}, *loom::schema_of<Mark>(),
              nullptr, nullptr, &emits, &provides, loom::kManifestVersion)));
    loom_value_free(m);

    // With an ask, built as the zen.CapabilityAsk value it is.
    LoomSchema* ask_shape = nullptr;
    REQUIRE(loom_known_schema("zen.CapabilityAsk", 17, 1, &ask_shape) == LOOM_OK);
    LoomValue* ask = nullptr;
    REQUIRE(loom_value_new(ask_shape, &ask) == LOOM_OK);
    REQUIRE(loom_value_set_bool(ask, 0, 1) == LOOM_OK);
    REQUIRE(loom_value_set_text(ask, 1, "", 0) == LOOM_OK);
    LoomList* roles = nullptr;
    REQUIRE(loom_list_new(&roles) == LOOM_OK);
    REQUIRE(loom_list_add_text(roles, "storage", 7) == LOOM_OK);
    REQUIRE(loom_value_set_list(ask, 2, roles) == LOOM_OK);
    REQUIRE(loom_manifest_make(accepted, 1, s.mark, ask, nullptr, 0, nullptr, nullptr, 0,
                               loom_manifest_oldest(), &m, kNoWords) == LOOM_OK);
    loom::CapabilityAsk cpp_ask;
    cpp_ask.network = true;
    cpp_ask.roles = {"storage"};
    CHECK(door_bytes(m) == loom::serialize(loom::encode_manifest(
                               {loom::schema_of<Everything>()}, *loom::schema_of<Mark>(), &cpp_ask,
                               nullptr, nullptr, nullptr, loom::kManifestOldest)));
    loom_value_free(m);
    // A manifest version with no section for a provided function is refused, not written short.
    CHECK(loom_manifest_make(accepted, 1, s.mark, nullptr, nullptr, 0, ins, outs, 1,
                             loom_manifest_oldest(), &m, kNoWords) == LOOM_ERR_ARGUMENT);
    CHECK(loom_manifest_make(accepted, 1, s.mark, nullptr, nullptr, 0, nullptr, nullptr, 0, 99,
                             &m, kNoWords) == LOOM_ERR_ARGUMENT);
    loom_value_free(ask);
    loom_schema_free(ask_shape);

    LoomValue* c = nullptr;
    REQUIRE(loom_creation_make(s.everything, &c) == LOOM_OK);
    CHECK(door_bytes(c) == loom::serialize(loom::encode_creation(*loom::schema_of<Everything>())));
    loom_value_free(c);

    LoomValue* a = nullptr;
    REQUIRE(loom_accepted_shapes_make(accepted, 2, &a) == LOOM_OK);
    CHECK(door_bytes(a) == loom::serialize(loom::encode_accepted_shapes(
                               {loom::schema_of<Everything>(), loom::schema_of<Step>()})));
    loom_value_free(a);
}

TEST_CASE("Loom's own shapes are found through the C door by name and version, as Loom defines them") {
    const auto found = [](std::string_view name, std::uint32_t version,
                          const std::shared_ptr<const loom::Schema>& expected) {
        LoomSchema* s = nullptr;
        REQUIRE(loom_known_schema(name.data(), name.size(), version, &s) == LOOM_OK);
        CHECK(loom_schema_content_id(s) == expected->content_id());
        loom_schema_free(s);
    };
    found("zen.Manifest", loom::kManifestVersion, loom::manifest_schema());
    found("zen.Manifest", loom::kManifestOldest, loom::manifest_schema(loom::kManifestOldest));
    found("zen.Creation", 1, loom::creation_schema());
    found("zen.AskEnded", 1, loom::schema_of<loom::AskEnded>());
    found("zen.AskEnded.Stage", 1, loom::schema_of<loom::AskEnded::Stage>());
    found("zen.DescribeAccepted", 1, loom::schema_of<loom::DescribeAccepted>());
    LoomSchema* s = nullptr;
    CHECK(loom_known_schema("Ping", 4, 1, &s) == LOOM_ERR_UNKNOWN);
    CHECK(s == nullptr);
    CHECK(loom_manifest_version() == loom::kManifestVersion);
    CHECK(loom_c_version() == LOOM_C_VERSION);
}

TEST_CASE("a registry holds one definition of a name and version, and refuses another through the C door") {
    DoorShapes s;
    LoomRegistry* r = nullptr;
    REQUIRE(loom_registry_new(&r) == LOOM_OK);
    REQUIRE(loom_registry_add(r, s.mark, kNoWords) == LOOM_OK);
    REQUIRE(loom_registry_add(r, s.mark, kNoWords) == LOOM_OK); // the same one again: nothing
    const std::vector<LoomTypeToken> int_t{{LOOM_INT, nullptr}};
    LoomSchema* other = make_record("Mark", 1, {field("at", int_t)});
    Collected words;
    CHECK(loom_registry_add(r, other, words.sink()) == LOOM_ERR_CONFLICT);
    CHECK_FALSE(words.bytes.empty());
    LoomSchema* found = nullptr;
    REQUIRE(loom_registry_find(r, "Mark", 4, 1, &found) == LOOM_OK);
    CHECK(loom_schema_same_identity(found, s.mark) == 1); // the one held stays
    loom_schema_free(found);
    CHECK(loom_registry_find(r, "Mark", 4, 2, &found) == LOOM_ERR_UNKNOWN);
    // A claim admitted at the shape the registry holds for it.
    const std::string bytes = loom::serialize(loom::to_value(Mark{3, std::nullopt}));
    LoomUnverified* u = nullptr;
    REQUIRE(loom_parse(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size(), &u) ==
            LOOM_OK);
    LoomValue* v = nullptr;
    CHECK(loom_admit_known(u, r, &v, kNoWords) == LOOM_OK);
    loom_value_free(v);
    loom_unverified_free(u);
    loom_schema_free(other);
    loom_registry_free(r);
}

} // TEST_SUITE("c_door")
