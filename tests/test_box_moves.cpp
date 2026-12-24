// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// A boxed weave handed to another Kernel, of this copy of Loom and of another (KERN-06,
// LOOM_ENABLE_WASM). Its box is a store of the copy that opened it: between two Kernels of one
// copy the store goes, and to another copy what it holds goes, byte for byte, into a box there.
// Then the door says what no Loom would, of a box's memory and beside it. Suite `box`, gate `box`.
// docs/reference/kernel.md#between-two-copies-of-loom

#include "other_loom/other_image.hpp"
#include "switchboard_fixtures.hpp"
#include "weavelib/box_probe_shapes.hpp"
#include "weavelib/made_protocol.hpp"

#include "kernel/wasm_box.hpp" // the bounds' owners

#include <zen/kernel/kernel.hpp>
#include <zen/serialize.hpp>
#include <zen/weave.hpp>

#include <doctest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace loom;
using namespace loom::detail;
using namespace other_loom;
using namespace sbfx;
using namespace box_probe;

namespace {

constexpr std::int64_t kMiB = std::int64_t{1} << 20;

Grant with_memory(std::int64_t bytes) {
    ResourceLimits limits;
    limits.memory_bytes = bytes;
    return Grant{}.allow_any().with_resources(limits);
}

AdmissionPolicy granting(const Grant& grant) {
    return [grant](const AdmissionRequest&) { return AdmissionVerdict::admit(grant, "the test"); };
}

/// A Kernel of this copy of Loom, and a native asker that asks its `box`.
struct Rig {
    Switchboard bus;
    Kernel kernel;
    Registered asker{};
    std::vector<BoxPong> answers;

    explicit Rig(const Grant& grant = Grant{}.allow_any()) : kernel(bus, granting(grant)) {
        asker = register_probe(bus, {schema_of<BoxPong>()});
        asker.weave->on_handle = [this](const Message& in, Bus&, ProbeWeave&) {
            answers.push_back(from_value<BoxPong>(in.payload));
        };
    }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    void load(const std::string& module = ZEN_BOX_PROBE) {
        const LoadResult lr = kernel.load("t", module, "probe");
        REQUIRE_MESSAGE(lr.ok, lr.error);
    }
    /// The answer to one ask, or one with `seq` 0 when none came.
    BoxPong ask(std::int64_t seq, std::int64_t size = 0) {
        answers.clear();
        bus.send_as(asker.id, kernel.weave_id("t"),
                    Message(to_value(BoxPing{seq, size}), WeaveId{}, WeaveId{}, 7));
        bus.drain_until_idle();
        return answers.empty() ? BoxPong{} : answers.back();
    }
    /// How many bytes it holds beside its state, or -1.
    std::int64_t held() { return ask(kHold).count; }
    Released release(const std::string& offer, ReleaseKind kind = ReleaseKind::Move) {
        Released r;
        std::string why;
        const AdoptionOffer to = AdoptionOffer::from_text(offer);
        const bool made = kind == ReleaseKind::Move ? kernel.release("t", to, &r, &why)
                                                    : kernel.copy("t", to, &r, &why);
        REQUIRE_MESSAGE(made, why);
        return r;
    }
    LoadResult takes(const ZenHandOver* door) { return kernel.adopt(door); }
    std::string offer() { return kernel.offer_adoption().text(); }
    std::int64_t count() {
        return bus.weave(kernel.weave_id("t"))->snapshot().get("count")->as_int();
    }
};

/// The probe's state as the other copy says it: the asks it counted.
std::int64_t counted(const Other& other) {
    std::string state;
    REQUIRE(other.api->state(other.o, "t", ZenByteSink{&state, &Forged::keep}) != 0);
    Admission a = admit(parse(state), schema_of<BoxProbeState>());
    REQUIRE(a.ok());
    return a.value().get("count")->as_int();
}

template <class T>
void send(const Other& other, const T& ask) {
    const std::string bytes = serialize(to_value(ask));
    REQUIRE(other.api->send(other.o, "t", reinterpret_cast<const std::uint8_t*>(bytes.data()),
                            bytes.size()) != 0);
}

/// What the giver keeps beside a box's memory with one field put another way, the shape spelled
/// out here on purpose: a drift in the kernel's own is a red case.
std::string beside_with(const std::string& bytes, const char* field, Cell value) {
    static const auto shape = SchemaBuilder("loom.kernel.HandOverBox", 1)
                                  .field("digest", Kind::Text)
                                  .field("weave", Kind::Int)
                                  .field("reloads", Kind::Int)
                                  .field("have_good", Kind::Bool)
                                  .field("last_good", Kind::Bytes)
                                  .field("made", Kind::Bool)
                                  .field("made_with", Kind::Bytes)
                                  .build();
    Admission a = admit(parse(bytes), shape);
    REQUIRE_MESSAGE(a.ok(), a.first_error().message());
    Value v = std::move(a).value();
    v.set(field, std::move(value));
    return serialize(v);
}

// ---- the probe's module with one section changed ------------------------------------------------

std::string leb(std::uint32_t v) {
    std::string out;
    do {
        const auto low = static_cast<char>(v & 0x7f);
        v >>= 7;
        out += static_cast<char>(v != 0 ? low | 0x80 : low);
    } while (v != 0);
    return out;
}

/// The probe's module with one entry more in the section `id`, `entry` its bytes.
std::string probe_with(char id, std::string_view entry) {
    std::ifstream in(ZEN_BOX_PROBE, std::ios::binary);
    const std::string all{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    REQUIRE(all.size() > 8);
    std::string out = all.substr(0, 8);
    std::size_t at = 8;
    bool changed = false;
    const auto number = [&](std::size_t& i) {
        std::uint32_t v = 0;
        for (int shift = 0;; shift += 7) {
            const auto byte = static_cast<unsigned char>(all.at(i++));
            v |= static_cast<std::uint32_t>(byte & 0x7f) << shift;
            if ((byte & 0x80) == 0) {
                return v;
            }
        }
    };
    while (at < all.size()) {
        const char section = all[at++];
        const std::uint32_t size = number(at);
        std::string body = all.substr(at, size);
        if (section == id) {
            std::size_t past = at;
            const std::uint32_t entries = number(past);
            body = leb(entries + 1) + body.substr(past - at) + std::string(entry);
            changed = true;
        }
        at += size;
        out += section + leb(static_cast<std::uint32_t>(body.size())) + body;
    }
    REQUIRE(changed);
    return out;
}

/// A module file of a case's own, removed with it.
class ModuleFile {
public:
    explicit ModuleFile(const std::string& bytes) {
        static int made = 0;
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() /
                ("zen-box-moves-" + std::to_string(now) + "-" + std::to_string(++made) + ".wasm");
        write(bytes);
    }
    ModuleFile(const ModuleFile&) = delete;
    ModuleFile& operator=(const ModuleFile&) = delete;
    ~ModuleFile() {
        std::error_code ec;
        std::filesystem::remove(path_, ec);
    }
    void write(const std::string& bytes) const {
        std::ofstream out(path_, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    std::string path() const { return path_.string(); }

private:
    std::filesystem::path path_;
};

} // namespace

TEST_SUITE("box") {

TEST_CASE("a boxed weave moves to another Kernel of its copy of Loom in the store it has") {
    Rig giver;
    giver.load();
    giver.ask(1);
    REQUIRE(giver.ask(kHold, 1000).count == 1000);
    Rig taker;
    const KernelLifetimeCounts before = kernel_lifetime_counts();
    Released r;
    std::string why;
    REQUIRE_MESSAGE(giver.kernel.release("t", taker.kernel.offer_adoption(), &r, &why), why);
    const LoadResult lr = taker.kernel.adopt(std::move(r));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    CHECK_FALSE(giver.kernel.is_loaded("t"));
    CHECK(taker.held() == 1000);
    const KernelLifetimeCounts after = kernel_lifetime_counts();
    CHECK(after.stores_opened == before.stores_opened);
    CHECK(after.stores_closed == before.stores_closed);
    CHECK(after.instances_created == before.instances_created);
}

TEST_CASE("a boxed weave moves to another copy of Loom and back as it runs: what it holds beside "
          "its state is there, what waited for it is served, and each giver's box is closed") {
    OtherImage image;
    Other other(image);
    auto giver = std::make_unique<Rig>();
    giver->load();
    for (std::int64_t i = 1; i <= 3; ++i) {
        REQUIRE(giver->ask(i).count == i);
    }
    REQUIRE(giver->ask(kHold, 200000).count == 200000); // more than the memory it started with
    giver->bus.send(giver->kernel.weave_id("t"), Message(to_value(BoxPing{9, 0})));
    const KernelLifetimeCounts before = kernel_lifetime_counts();
    const std::int64_t made = image.api->made();
    Released r = giver->release(other.offer());
    REQUIRE(r.between_looms() != nullptr);
    CHECK(other.adopts(r.between_looms()) == "");
    CHECK_FALSE(giver->kernel.is_loaded("t"));
    CHECK_FALSE(giver->bus.role_holder("probe").valid());
    CHECK(kernel_lifetime_counts().instances_destroyed == before.instances_destroyed + 1);
    CHECK(kernel_lifetime_counts().stores_closed == before.stores_closed + 1);
    CHECK(image.api->made() == made + 1);
    r = Released{};
    giver.reset(); // the giver's bus and Kernel, and every store of it

    CHECK(counted(other) == 4);
    image.api->turn(other.o);
    CHECK(counted(other) == 5); // the ask that waited
    send(other, BoxPing{kHold, 50});
    image.api->turn(other.o);
    CHECK(counted(other) == 6);

    Rig back;
    const LoadResult lr = back.takes(other.releases(back.offer()));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    CHECK(image.api->holds(other.o, "t") == 0);
    CHECK(back.bus.role_holder("probe") == lr.id);
    CHECK(back.held() == 200050);
    CHECK(back.count() == 7);
    CHECK(back.kernel.reload_from("t", ZEN_BOX_PROBE).reloaded);
    CHECK(back.count() == 7);  // its state, by a reload
    CHECK(back.held() == 0);   // which is all a reload keeps
}

TEST_CASE("a copy of a boxed weave for another copy of Loom is revived from its state, and the "
          "original runs on with what it holds") {
    OtherImage image;
    Other other(image);
    Rig giver;
    giver.load();
    giver.ask(1);
    REQUIRE(giver.ask(kHold, 1000).count == 1000);
    Released r = giver.release(other.offer(), ReleaseKind::Copy);
    REQUIRE(other.adopts(r.between_looms()) == "");
    CHECK(counted(other) == 2);
    CHECK(giver.held() == 1000);
    Rig back;
    REQUIRE(back.takes(other.releases(back.offer())).ok);
    CHECK(back.held() == 0);
}

TEST_CASE("a boxed weave that moved keeps the reloads its traps spent, and is revived there from "
          "the state it had here") {
    OtherImage image;
    Other other(image);
    Rig giver;
    giver.load();
    giver.ask(1);
    giver.ask(kTrap);
    REQUIRE(has(giver.kernel.containment("t"), "reloads after a trap: 1 of 2 spent"));
    Released r = giver.release(other.offer());
    REQUIRE(other.adopts(r.between_looms()) == "");
    send(other, BoxPing{kTrap, 0}); // before any ask completed there
    image.api->turn(other.o);
    CHECK(counted(other) == 1);
    Rig back;
    REQUIRE(back.takes(other.releases(back.offer())).ok);
    CHECK(has(back.kernel.containment("t"), "reloads after a trap: 2 of 2 spent"));
    CHECK(back.ask(2).count == 2);
    back.ask(kTrap);
    CHECK(has(back.kernel.containment("t"), "quarantined"));

    // Quarantined it goes nowhere as it runs, and its last state is still a copy's to take.
    Released none = back.release(other.offer());
    CHECK(has(other.adopts(none.between_looms()), "quarantined after a trap"));
    CHECK(back.kernel.is_loaded("t"));
    none = back.release(other.offer(), ReleaseKind::Copy);
    CHECK(other.adopts(none.between_looms()) == "");
    CHECK(counted(other) == 2);
}

TEST_CASE("the memory a box holds is its adopter's to grant: more than that is refused with the "
          "weave where it was, and a grant that has room takes it") {
    OtherImage image;
    Other other(image); // whose policy names no memory: the box's default
    Rig giver(with_memory(256 * kMiB));
    giver.load();
    const std::int64_t held = kBoxDefaultMemoryBytes + kMiB;
    REQUIRE(giver.ask(kHold, held).count == held);
    Released r = giver.release(other.offer());
    const std::string why = other.adopts(r.between_looms());
    CAPTURE(why);
    CHECK(has(why, "is less than the module already holds"));
    CHECK(image.api->holds(other.o, "t") == 0);
    CHECK(giver.held() == held);

    // Back from there, through a Kernel that grants it.
    Rig roomy(with_memory(128 * kMiB));
    Released again = giver.release(roomy.offer());
    REQUIRE(roomy.kernel.adopt(std::move(again)).ok);
    CHECK(roomy.held() == held);
    CHECK(has(roomy.kernel.containment("t"), "memory<=128MiB (the grant's)"));
}

TEST_CASE("a module that keeps more than its memory from one entry to the next does not go to "
          "another copy as it runs, and is copied there") {
    OtherImage image;
    Other other(image);
    // One more global its code may change, a number; one that has a constant's place; and one
    // whose first value is another global's.
    struct Case {
        std::string_view entry;
        const char* why; ///< or null: it goes
    };
    using namespace std::string_view_literals;
    for (const Case& c : {Case{"\x7f\x01\x41\x00\x0b"sv, "2 globals its code changes"},
                          Case{"\x7f\x00\x41\x00\x0b"sv, nullptr},
                          Case{"\x7e\x00\x42\xff\x00\x0b"sv, nullptr},
                          Case{"\x70\x00\xd0\x70\x0b"sv, "globals the box cannot read"}}) {
        CAPTURE(c.why);
        const ModuleFile file(probe_with('\x06', c.entry));
        Rig giver;
        giver.load(file.path());
        REQUIRE(giver.ask(kHold, 1000).count == 1000);
        Released r = giver.release(other.offer());
        const std::string said = other.adopts(r.between_looms());
        if (c.why == nullptr) {
            CHECK(said == "");
            CHECK_FALSE(giver.kernel.is_loaded("t"));
        } else {
            CHECK(has(said, c.why));
            CHECK(giver.held() == 1000);
            r = giver.release(other.offer(), ReleaseKind::Copy);
            CHECK(other.adopts(r.between_looms()) == "");
        }
        CHECK(image.api->unload(other.o, "t") != 0);
    }
    // Its memory is the one a box has: a module with a second is not opened at all.
    const ModuleFile two(probe_with('\x05', "\x00\x01"sv));
    Rig giver;
    CHECK(has(giver.kernel.load("t", two.path()).error, "memory count too high"));
}

TEST_CASE("a boxed weave made with a value goes with it: a trap there makes it with the same one") {
    OtherImage image;
    Other other(image);
    Rig giver;
    const LoadResult lr =
        giver.kernel.load("t", ZEN_BOX_MADE, std::vector<std::string>{},
                          Creation::of(to_value(made::MadeSetup{"north", 7})));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    Released r = giver.release(other.offer());
    REQUIRE(other.adopts(r.between_looms()) == "");
    send(other, made::MadeAsk{made::kMadeTrap});
    image.api->turn(other.o);
    Rig back;
    const LoadResult again = back.takes(other.releases(back.offer()));
    REQUIRE_MESSAGE(again.ok, again.error);
    CHECK(has(back.kernel.containment("t"), "reloads after a trap: 1 of"));
    std::vector<made::MadeTold> told;
    Registered asker = register_probe(back.bus, {schema_of<made::MadeTold>()});
    asker.weave->on_handle = [&](const Message& in, Bus&, ProbeWeave&) {
        told.push_back(from_value<made::MadeTold>(in.payload));
    };
    back.bus.send_as(asker.id, again.id,
                     Message(to_value(made::MadeAsk{1}), asker.id, WeaveId{}, 7));
    back.bus.drain_until_idle();
    REQUIRE(told.size() == 1);
    CHECK(told[0].place == "north");
    CHECK(told[0].limit == 7);
}

TEST_CASE("the module there is the one that runs, by its bytes: a file changed since is refused") {
    OtherImage image;
    Other other(image);
    std::ifstream in(ZEN_BOX_PROBE, std::ios::binary);
    const std::string probe{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const ModuleFile file(probe);
    Rig giver;
    giver.load(file.path());
    REQUIRE(giver.ask(kHold, 1000).count == 1000);
    file.write(probe_with('\x06', std::string_view("\x7f\x00\x41\x00\x0b", 5)));
    Released r = giver.release(other.offer());
    CHECK(has(other.adopts(r.between_looms()), "the module there is another than the one it runs"));
    CHECK(giver.held() == 1000);
    file.write(probe);
    r = giver.release(other.offer());
    CHECK(other.adopts(r.between_looms()) == "");
}

TEST_CASE("what a door says of a box that no box holds is refused, with the weave its giver's as "
          "it was and nothing left at the adopter") {
    OtherImage image;
    Other other(image);
    Rig giver;
    giver.load();
    giver.ask(1);
    REQUIRE(giver.ask(kHold, 200000).count == 200000);
    Released r = giver.release(other.offer());
    Forged forged(r.between_looms());
    const ZenHandOver good = forged.door;
    const std::int64_t made = image.api->made();
    const std::int64_t destroyed = image.api->destroyed();
    const auto refused = [&](const char* why) {
        const std::string said = other.adopts(&forged.door);
        CAPTURE(said);
        CHECK(has(said, why));
        CHECK(forged.taken == 0);
        CHECK(image.api->holds(other.o, "t") == 0);
        CHECK(image.api->made() - made == image.api->destroyed() - destroyed);
        forged.door = good;
        forged.beside = {};
        forged.memory = {};
        forged.release = {};
        CHECK(giver.held() == 200000);
    };
    // Said to be boxed where a library is, and said to be none.
    forged.release = [](const std::string& s) {
        return with_field(s, "path", Cell::text(ZEN_SO_WEAVE));
    };
    refused("the image there is no module");
    forged.release = [](const std::string& s) { return with_field(s, "boxed", Cell::boolean(false)); };
    refused("names no running weave");
    forged.door.box = nullptr;
    refused("does not say what 't' holds in its box");
    forged.door.size = offsetof(ZenHandOver, box);
    refused("does not say what 't' holds in its box");
    forged.beside = [](const std::string&) { return std::string("no value"); };
    refused("does not pass this Kernel's gate");
    forged.beside = [](const std::string&) { return serialize(ping(1)); };
    refused("does not pass this Kernel's gate");
    forged.beside = [](const std::string& s) {
        return beside_with(s, "digest", Cell::text(std::string(64, '0')));
    };
    refused("the module there is another");
    forged.beside = [](const std::string& s) { return beside_with(s, "reloads", Cell::integer(-1)); };
    refused("of none");
    forged.memory = [](const std::string&) { return std::string(); };
    refused("holds no less than");
    forged.memory = [](const std::string& s) { return s.substr(0, 65536); };
    refused("holds no less than");
    forged.memory = [](const std::string& s) { return s.substr(0, s.size() - 1); };
    refused("of none");
    // Whole pages of nothing: the weave is not there, and what runs in its place is the module's.
    for (const std::int64_t weave : {std::int64_t{0}, std::int64_t{0x7fffff00}}) {
        forged.beside = [weave](const std::string& s) {
            return beside_with(s, "weave", Cell::integer(weave));
        };
        forged.memory = [](const std::string& s) { return std::string(s.size(), '\xff'); };
        refused("trapped");
    }
    // More than its adopter grants, all of it said to be there.
    forged.memory = [](const std::string& s) {
        return s + std::string(static_cast<std::size_t>(kBoxDefaultMemoryBytes), '\0');
    };
    refused("is less than the module already holds");

    // Its giver keeps it when it says so last of all, after the box there holds it.
    forged.refuses_take = "changed its mind";
    CHECK(has(other.adopts(&forged.door), "changed its mind"));
    CHECK(forged.taken == 1);
    CHECK(image.api->holds(other.o, "t") == 0);
    CHECK(image.api->made() - made == image.api->destroyed() - destroyed);
    CHECK(giver.held() == 200000);
    forged.refuses_take.clear();
    CHECK(other.adopts(&forged.door) == "");
    CHECK_FALSE(giver.kernel.is_loaded("t"));
}

TEST_CASE("the door tells nothing of a box to who does not name the offer") {
    OtherImage image;
    Other other(image);
    Rig giver;
    giver.load();
    Released r = giver.release(other.offer());
    const ZenHandOver* door = r.between_looms();
    const std::string guess(32, '0');
    for (const char* number : {guess.c_str(), "", static_cast<const char*>(nullptr)}) {
        std::string beside;
        std::string memory;
        std::string why;
        CHECK(door->box(door->ctx, number, ZenByteSink{&beside, &Forged::keep},
                        ZenByteSink{&memory, &Forged::keep},
                        ZenByteSink{&why, &Forged::keep}) == ZEN_ERR_REFUSED);
        CHECK(beside.empty());
        CHECK(memory.empty());
        CHECK(why == "the release is to another offer");
    }
    CHECK(other.adopts(door) == "");
}

TEST_CASE("a copy of Loom lets go of the modules and the runtime it keeps when a host says so, "
          "and not while a module is open") {
    const auto compiled = [] { return kernel_lifetime_counts().modules_compiled; };
    CHECK(let_go_of_modules()); // no case before this left one open
    {
        Rig rig;
        rig.load();
        CHECK_FALSE(let_go_of_modules());
        CHECK(rig.ask(1).count == 1);
    }
    const std::uint64_t before = compiled();
    CHECK(let_go_of_modules());
    CHECK(let_go_of_modules()); // there is nothing to let go of
    Rig rig;
    rig.load();
    CHECK(compiled() == before + 1);
    CHECK(rig.ask(1).count == 1);

    OtherImage image; // and so does another copy, of its own
    {
        Other other(image);
        Released r = rig.release(other.offer());
        REQUIRE(other.adopts(r.between_looms()) == "");
        CHECK(image.api->let_go_of_modules() == 0);
        CHECK(let_go_of_modules());
        CHECK(counted(other) == 1);
    }
    CHECK(image.api->let_go_of_modules() != 0);
}

} // TEST_SUITE("box")
