// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Parity, both ways: each weave of tests/weaves is written once in Odin and once in C++, and a
// host on Loom loads both and holds them to one standard. Their shapes have one content id; one
// weave writes one manifest, one creation shape, one policy and one snapshot in either language,
// or the difference is named; an Odin weave answers a C++ one and the reverse; the same wrong act
// draws the same refusal; a call is answered alike. Run with the folder the weaves were built in.

#include "../examples/example_host.hpp"
#include "image.hpp"
#include "weaves/cpp/shapes.hpp"

#include <zen/kernel/schema_codec.hpp>
#include <zen/weave/ask_ended.hpp>

#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

int failures = 0;
int checks = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(cond)) {                                                                             \
            ++failures;                                                                            \
            std::cerr << "  FAILED line " << __LINE__ << ": " #cond "\n";                          \
        }                                                                                          \
    } while (0)

using SchemaPtr = std::shared_ptr<const loom::Schema>;

std::string folder;

std::string library(const std::string& name) {
#if defined(_WIN32)
    return folder + "/" + name + ".dll";
#else
    return folder + "/" + name + ".so";
#endif
}

/// A manifest read back as the host reads it: admitted, its nested shapes resolved.
struct Manifest {
    std::vector<SchemaPtr> accepted;
    SchemaPtr state;
    std::optional<loom::CapabilityAsk> ask;
    std::vector<SchemaPtr> emits;
    std::vector<loom::ProvidedShapes> provides;
    std::vector<SchemaPtr> all; // every shape it names or nests
};

Manifest read_manifest(const std::string& bytes) {
    loom::Admission a = loom::admit(loom::parse(bytes), loom::manifest_schema());
    if (!a.ok()) {
        throw std::runtime_error("a manifest the gate refused: " + a.first_error().message());
    }
    const loom::Value& m = a.value();
    loom::Registry deps;
    loom::decode_referenced(m, deps);
    Manifest out;
    if (const loom::Cell* refs = m.get("referenced")) {
        for (const loom::Cell& c : refs->as_list()) {
            out.all.push_back(loom::decode_schema(*c.as_message(), deps));
        }
    }
    const auto list = [&](const char* field) {
        std::vector<SchemaPtr> shapes;
        if (const loom::Cell* c = m.get(field)) {
            for (const loom::Cell& e : c->as_list()) {
                shapes.push_back(loom::decode_schema(*e.as_message(), deps));
                out.all.push_back(shapes.back());
            }
        }
        return shapes;
    };
    out.accepted = list("accepted");
    out.emits = list("emits");
    out.state = loom::decode_schema(*m.get("state")->as_message(), deps);
    out.all.push_back(out.state);
    if (const loom::Cell* r = m.get("requests")) {
        out.ask = loom::decode_capability_ask(*r->as_message());
    }
    if (const loom::Cell* p = m.get("provides")) {
        for (const loom::Cell& e : p->as_list()) {
            const loom::Value& one = *e.as_message();
            loom::ProvidedShapes f{loom::decode_schema(*one.get("input")->as_message(), deps),
                                   loom::decode_schema(*one.get("output")->as_message(), deps)};
            out.all.push_back(f.input);
            out.all.push_back(f.output);
            out.provides.push_back(f);
        }
    }
    return out;
}

SchemaPtr named(const Manifest& m, const std::string& name) {
    for (const SchemaPtr& s : m.all) {
        if (s->name() == name) {
            return s;
        }
    }
    return nullptr;
}

std::string json_of(const loom::Value& v) { return loom::compat::serialize(v); }
const std::string kSetup = json_of(loom::to_value(twin::Setup{5, "five"}));

/// One image's instance, made from nothing or with the setup, and destroyed after.
struct Made {
    witness::Image image;
    void* instance;
    Made(const std::string& path, bool with_setup)
        : image(path),
          instance(with_setup ? image.create_with(loom::serialize(loom::to_value(twin::Setup{5, "five"})))
                              : image.create()) {
        if (instance == nullptr) {
            throw std::runtime_error(path + " made no instance");
        }
    }
    ~Made() { image.destroy(instance); }
};

void an_odin_shape_has_its_cpp_twins_content_id() {
    const auto has = [](const Manifest& m, const std::string& name, const SchemaPtr& twin_shape) {
        const SchemaPtr s = named(m, name);
        CHECK(s != nullptr);
        CHECK(s != nullptr && s->content_id() == twin_shape->content_id());
        CHECK(s != nullptr && loom::same_identity(*s, *twin_shape));
    };
    {
        Made odin(library("answerer-odin"), false);
        const Manifest m = read_manifest(odin.image.describe(odin.instance));
        has(m, "Ping", loom::schema_of<twin::Ping>());
        has(m, "Pong", loom::schema_of<twin::Pong>());
        has(m, "Count", loom::schema_of<twin::Count>());
    }
    {
        Made odin(library("asker-odin"), false);
        const Manifest m = read_manifest(odin.image.describe(odin.instance));
        has(m, "Go", loom::schema_of<twin::Go>());
        has(m, "Heard", loom::schema_of<twin::Heard>());
        has(m, "zen.AskEnded", loom::schema_of<loom::AskEnded>());
        has(m, "zen.AskEnded.Stage", loom::schema_of<loom::AskEnded::Stage>());
        has(m, "zen.AskEnded.Queued", loom::schema_of<loom::AskNotDelivered>());
    }
    {
        Made odin(library("wrongdoer-odin"), false);
        const Manifest m = read_manifest(odin.image.describe(odin.instance));
        has(m, "Try", loom::schema_of<twin::Try>());
        has(m, "Outcomes", loom::schema_of<twin::Outcomes>());
    }
    {
        Made odin(library("maker-odin"), true);
        const Manifest m = read_manifest(odin.image.describe(odin.instance));
        has(m, "Made", loom::schema_of<twin::Made>());
        has(m, "Mark", loom::schema_of<twin::Mark>());
        has(m, "Step", loom::schema_of<twin::Step>());
        has(m, "Moved", loom::schema_of<twin::Moved>());
        has(m, "Color", loom::schema_of<twin::Color>());
        has(m, "Bump", loom::schema_of<twin::Bump>());
        has(m, "Add", loom::schema_of<twin::Add>());
        has(m, "Sum", loom::schema_of<twin::Sum>());
        has(m, "zen.DescribeAccepted", loom::schema_of<loom::DescribeAccepted>());
    }
    {
        Made odin(library("caller-odin"), false);
        has(read_manifest(odin.image.describe(odin.instance)), "Calls",
            loom::schema_of<twin::Calls>());
    }
}

bool is_poke_door(const SchemaPtr& s) { return s->name().rfind("zen.Poke", 0) == 0; }

void one_weave_in_both_writes_one_manifest_less_the_poke_doors() {
    for (const std::string weave : {"answerer", "asker", "wrongdoer", "maker", "caller"}) {
        const bool with_setup = weave == "maker";
        Made odin(library(weave + "-odin"), with_setup);
        Made cpp(library(weave + "-cpp"), with_setup);
        const std::string odin_bytes = odin.image.describe(odin.instance);
        const Manifest c = read_manifest(cpp.image.describe(cpp.instance));
        // The named difference: a C++ weave on WeaveBase accepts the five zen.Poke* doors its
        // construction layer answers from the state's access model, and an Odin weave does not.
        std::vector<SchemaPtr> accepted;
        std::size_t pokes = 0;
        for (const SchemaPtr& s : c.accepted) {
            if (is_poke_door(s)) {
                ++pokes;
            } else {
                accepted.push_back(s);
            }
        }
        CHECK(pokes == 5);
        const std::string cpp_less_pokes = loom::serialize(loom::encode_manifest(
            accepted, *c.state, c.ask ? &*c.ask : nullptr, nullptr, &c.emits, &c.provides,
            loom::kManifestVersion));
        CHECK(odin_bytes == cpp_less_pokes);
        if (odin_bytes != cpp_less_pokes) {
            std::cerr << "    " << weave << ": the Odin manifest is not the C++ one less its poke doors\n";
        }
        CHECK(odin.image.abi->manifest_version == cpp.image.abi->manifest_version);
    }
}

void one_weave_in_both_writes_one_creation_one_policy_and_one_snapshot() {
    Made odin(library("maker-odin"), true);
    Made cpp(library("maker-cpp"), true);
    CHECK(odin.image.describe_creation() == cpp.image.describe_creation());
    CHECK(!odin.image.describe_creation().empty());
    CHECK(odin.image.policy(odin.instance) == cpp.image.policy(cpp.instance));
    CHECK(odin.image.snapshot(odin.instance) == cpp.image.snapshot(cpp.instance));
    // A weave made with nothing writes no creation shape, in either language.
    witness::Image odin_answerer(library("answerer-odin"));
    witness::Image cpp_answerer(library("answerer-cpp"));
    CHECK(odin_answerer.describe_creation().empty());
    CHECK(cpp_answerer.describe_creation().empty());
    // Revived from the other's snapshot, each writes it back byte for byte: as made, and once
    // bumped, when its optional field holds a value and its union another case.
    const std::string bytes = cpp.image.snapshot(cpp.instance);
    CHECK(odin.image.revive(odin.instance, bytes) == ZEN_OK);
    CHECK(odin.image.snapshot(odin.instance) == bytes);
    CHECK(cpp.image.handle(cpp.instance, loom::serialize(loom::to_value(twin::Bump{2}))) == ZEN_OK);
    const std::string bumped = cpp.image.snapshot(cpp.instance);
    CHECK(bumped != bytes);
    CHECK(odin.image.revive(odin.instance, bumped) == ZEN_OK);
    CHECK(odin.image.snapshot(odin.instance) == bumped);
}

struct Tapped {
    loom::WeaveId sender;
    std::string reason;
};

void odin_and_cpp_weaves_talk_both_ways_and_keep_one_snapshot(int argc, char** argv) {
    example::Host host(argc, argv);
    const loom::WeaveId answerer_odin = host.load("answerer-odin", library("answerer-odin"), {"answerer.odin"});
    const loom::WeaveId answerer_cpp = host.load("answerer-cpp", library("answerer-cpp"), {"answerer.cpp"});
    const loom::WeaveId asker_odin = host.load("asker-odin", library("asker-odin"), {"asker.odin"});
    const loom::WeaveId asker_cpp = host.load("asker-cpp", library("asker-cpp"), {"asker.cpp"});
    // A C++ asker asks the Odin answerer, and an Odin asker the C++ one: personally, then as the
    // role each holds.
    const auto go = [&](loom::WeaveId to, twin::Go g) {
        host.bus.send(to, loom::Message(loom::to_value(g)));
        host.bus.drain_until_idle();
    };
    go(asker_cpp, {"answerer.odin", 1, ""});
    go(asker_odin, {"answerer.cpp", 1, ""});
    go(asker_cpp, {"answerer.odin", 2, "asker.cpp"});
    go(asker_odin, {"answerer.cpp", 2, "asker.odin"});
    const twin::Heard heard_by_cpp = host.state<twin::Heard>(asker_cpp);
    const twin::Heard heard_by_odin = host.state<twin::Heard>(asker_odin);
    CHECK(heard_by_cpp.asked == 2);
    CHECK(heard_by_cpp.answered == 2);   // the Odin answerer's answers, by Loom's word
    CHECK(heard_by_odin.answered == 2);  // the C++ answerer's
    CHECK(heard_by_cpp.unsolicited == 4); // every publication, from both answerers
    CHECK(host.bus.snapshot_bytes(asker_cpp) == host.bus.snapshot_bytes(asker_odin));
    const twin::Count odin_count = host.state<twin::Count>(answerer_odin);
    const twin::Count cpp_count = host.state<twin::Count>(answerer_cpp);
    CHECK(odin_count.handled == 2);
    CHECK(odin_count.authored == "asker.cpp"); // the last ask was authored as the C++ asker's role
    CHECK(odin_count.addressed == "answerer.odin");
    CHECK(cpp_count.authored == "asker.odin");
    CHECK(cpp_count.addressed == "answerer.cpp");
    CHECK(odin_count.turn_known == cpp_count.turn_known);
    // An ask to a role nobody holds ends, told to the asker, in both.
    go(asker_cpp, {"vacant", 3, ""});
    go(asker_odin, {"vacant", 3, ""});
    CHECK(host.state<twin::Heard>(asker_cpp).ended == 1);
    CHECK(host.bus.snapshot_bytes(asker_cpp) == host.bus.snapshot_bytes(asker_odin));
}

void the_same_wrong_act_draws_the_same_refusal(int argc, char** argv) {
    // The wrongdoers may answer with a Pong and may say nothing else.
    loom::Grant pong_only;
    pong_only.allow_to_any("Pong", 1);
    example::Host host(argc, argv, {{"wrongdoer-odin", pong_only}, {"wrongdoer-cpp", pong_only}});
    const loom::WeaveId target = host.load("answerer-odin", library("answerer-odin"), {"answerer"});
    const loom::WeaveId odin = host.load("wrongdoer-odin", library("wrongdoer-odin"), {"wrongdoer.odin"});
    const loom::WeaveId cpp = host.load("wrongdoer-cpp", library("wrongdoer-cpp"), {"wrongdoer.cpp"});
    const loom::WeaveId asker = host.load("asker-cpp", library("asker-cpp"));
    std::vector<Tapped> refused;
    host.bus.add_observer([&](const loom::BusEvent& e) {
        if (e.kind == loom::EventKind::Refused && (e.sender == odin || e.sender == cpp)) {
            refused.push_back({e.sender, loom::name_of(e.refusal.reason)});
        }
    });
    for (const loom::WeaveId w : {odin, cpp}) {
        for (const std::int64_t act : {1, 3, 4}) {
            host.bus.send(w, loom::Message(loom::to_value(twin::Try{act, static_cast<std::int64_t>(target.value)})));
            host.bus.drain_until_idle();
        }
    }
    host.bus.send(asker, loom::Message(loom::to_value(twin::Go{"wrongdoer.odin", 7, ""})));
    host.bus.drain_until_idle();
    host.bus.send(asker, loom::Message(loom::to_value(twin::Go{"wrongdoer.cpp", 7, ""})));
    host.bus.drain_until_idle();

    const twin::Outcomes o = host.state<twin::Outcomes>(odin);
    CHECK((o.acts == std::vector<std::int64_t>{1, 3, 4, 2, 2}));
    // A send with no grant is queued, and refused at delivery; an ask that could not be told its
    // end and speech as a role not held queue nothing; the second answer is refused.
    CHECK((o.queued == std::vector<std::int64_t>{1, 0, 0, 1, 0}));
    CHECK((o.refusals == std::vector<std::int64_t>{0, 3, 2, 0, 0}));
    CHECK(host.bus.snapshot_bytes(odin) == host.bus.snapshot_bytes(cpp));
    // What the bus said of each refusal, in order, is one list for the two.
    std::vector<std::string> by_odin, by_cpp;
    for (const Tapped& t : refused) {
        (t.sender == odin ? by_odin : by_cpp).push_back(t.reason);
    }
    CHECK(!by_odin.empty() && by_odin.front() == "CapabilityDenied");
    CHECK(by_odin == by_cpp);
    CHECK(host.state<twin::Heard>(asker).answered == 2); // one answer each, never two
}

void a_call_is_answered_and_refused_alike(int argc, char** argv) {
    loom::Grant calls;
    for (const char* role : {"maker.odin", "maker.cpp", "vacant"}) {
        calls.allow_call(role, "Add", 1);
    }
    example::Host host(argc, argv, {{"caller-odin", calls}, {"caller-cpp", calls}});
    host.load("maker-odin", library("maker-odin"), {"maker.odin"}, kSetup);
    host.load("maker-cpp", library("maker-cpp"), {"maker.cpp"}, kSetup);
    const loom::WeaveId odin = host.load("caller-odin", library("caller-odin"));
    const loom::WeaveId cpp = host.load("caller-cpp", library("caller-cpp"));
    for (const loom::WeaveId w : {odin, cpp}) {
        for (const char* role : {"maker.odin", "maker.cpp", "nobody", "vacant"}) {
            host.bus.send(w, loom::Message(loom::to_value(twin::Go{role, 4, ""})));
            host.bus.drain_until_idle();
        }
    }
    const twin::Calls c = host.state<twin::Calls>(odin);
    CHECK((c.answers == std::vector<std::int64_t>{5, 5, 0, 0}));
    CHECK((c.refusals == std::vector<std::int64_t>{
               0, 0, static_cast<std::int64_t>(loom::CallRefusal::NotAuthorized),
               static_cast<std::int64_t>(loom::CallRefusal::NoHolder)}));
    CHECK(host.bus.snapshot_bytes(odin) == host.bus.snapshot_bytes(cpp));
}

void a_making_is_refused_in_the_same_words(int argc, char** argv) {
    example::Host host(argc, argv);
    const std::string below = json_of(loom::to_value(twin::Setup{-1, "below"}));
    CHECK(!host.try_load("maker-odin", library("maker-odin"), {}, below).valid());
    const std::string odin_words = host.last_answer();
    CHECK(!host.try_load("maker-cpp", library("maker-cpp"), {}, below).valid());
    const std::string cpp_words = host.last_answer();
    CHECK(odin_words.find("a start below zero") != std::string::npos);
    CHECK(cpp_words.find("a start below zero") != std::string::npos);
    // Made with nothing, a weave made with a value refuses alike.
    CHECK(!host.try_load("maker-odin", library("maker-odin")).valid());
    const std::string odin_none = host.last_answer();
    CHECK(!host.try_load("maker-cpp", library("maker-cpp")).valid());
    CHECK(odin_none == host.last_answer());
    // And made with what it declares, both are made, and keep one snapshot after one Bump.
    const loom::WeaveId odin = host.load("maker-odin", library("maker-odin"), {}, kSetup);
    const loom::WeaveId cpp = host.load("maker-cpp", library("maker-cpp"), {}, kSetup);
    for (const loom::WeaveId w : {odin, cpp}) {
        host.bus.send(w, loom::Message(loom::to_value(twin::Bump{3})));
        host.bus.drain_until_idle();
    }
    const twin::Made m = host.state<twin::Made>(odin);
    CHECK(m.count == 8);
    CHECK(m.note == std::optional<std::string>("bumped"));
    CHECK(m.color == twin::Color::blue);
    CHECK((m.marks.size() == 2 && m.marks[1].tags == std::vector<std::string>{"x", "y"}));
    CHECK(host.bus.snapshot_bytes(odin) == host.bus.snapshot_bytes(cpp));
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: parity <folder of the weave libraries>\n";
        return 2;
    }
    folder = argv[1];
    const struct {
        const char* name;
        void (*run)(int, char**);
    } cases[] = {
        {"an Odin shape has its C++ twin's content id",
         [](int, char**) { an_odin_shape_has_its_cpp_twins_content_id(); }},
        {"one weave in both writes one manifest, less the C++ poke doors",
         [](int, char**) { one_weave_in_both_writes_one_manifest_less_the_poke_doors(); }},
        {"one weave in both writes one creation shape, one policy and one snapshot",
         [](int, char**) { one_weave_in_both_writes_one_creation_one_policy_and_one_snapshot(); }},
        {"Odin and C++ weaves talk both ways and keep one snapshot",
         odin_and_cpp_weaves_talk_both_ways_and_keep_one_snapshot},
        {"the same wrong act draws the same refusal", the_same_wrong_act_draws_the_same_refusal},
        {"a call is answered and refused alike", a_call_is_answered_and_refused_alike},
        {"a making is refused in the same words", a_making_is_refused_in_the_same_words},
    };
    for (const auto& c : cases) {
        const int before = failures;
        try {
            c.run(argc, argv);
        } catch (const std::exception& e) {
            ++failures;
            std::cerr << "  FAILED: threw " << e.what() << "\n";
        }
        std::cout << (failures == before ? "ok      " : "FAILED  ") << c.name << "\n";
    }
    std::cout << checks << " checks, " << failures << " failed\n";
    return failures == 0 ? 0 : 1;
}
