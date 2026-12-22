// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Suite `adoption`: one weave handed from one Kernel to another in this process (KERN-06). The
// target offers, the giver releases to that offer, and only the target adopts what was released
// to it, once: whole, as a move, or as a copy revived from its state. What was waiting for the
// weave goes with it, each ask ends once, and the adopter's bus says it came. Two Switchboards in
// one process stand for the two hosts; every weave here is a loaded fixture, so what crosses is a
// real instance of a real image.

#include "switchboard_fixtures.hpp"
#include "weavelib/ask_protocol.hpp"
#include "weavelib/call_protocol.hpp"

#include <zen/gate.hpp>
#include <zen/kernel/adopted.hpp>
#include <zen/kernel/kernel.hpp>
#include <zen/serialize.hpp>
#include <zen/weave.hpp>
#include <zen/weave/ask_ended.hpp>

#include <doctest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace loom;
using namespace sbfx;

namespace {

/// The plain fixture's count, read from its snapshot (Counter v1).
std::int64_t count_of(Switchboard& bus, WeaveId id) {
    Unverified u = parse(bus.snapshot_bytes(id));
    Admission a = admit(u, counter_schema());
    REQUIRE(a.ok());
    return a.value().get("count")->as_int();
}

/// The deferring fixture's state (Counter v4), spelled out again on purpose, as suite `kernel`
/// does: a definition shared with the library under test would cancel out a drift in either.
struct Steward {
    std::int64_t deferred = 0; ///< did the last Ping yield a kept answer right?
    std::int64_t spent = 0;    ///< how many of its spends the bus accepted
};
Steward steward_of(Switchboard& bus, WeaveId id) {
    static const auto schema = SchemaBuilder("Counter", 4)
                                   .field("count", Kind::Int)
                                   .field("deferred", Kind::Int)
                                   .field("spent", Kind::Int)
                                   .field("token", Kind::Int)
                                   .build();
    Unverified u = parse(bus.snapshot_bytes(id));
    Admission a = admit(u, schema);
    REQUIRE(a.ok());
    return Steward{a.value().get("deferred")->as_int(), a.value().get("spent")->as_int()};
}

/// Loads the plain fixture as `t` at role `counter` and drives it to count 3, its replies going
/// to a probe on the same bus, which is what lets a case see what it may say there.
WeaveId loaded_at_three(Switchboard& bus, Kernel& kernel) {
    Registered recorder = register_probe(bus, {pong_schema()});
    LoadResult lr = kernel.load("t", ZEN_SO_WEAVE, "counter");
    REQUIRE_MESSAGE(lr.ok, lr.error);
    for (int i = 0; i < 3; ++i) {
        bus.send(lr.id, Message(ping(1), WeaveId{}, recorder.id));
    }
    bus.drain_until_idle();
    REQUIRE(count_of(bus, lr.id) == 3);
    REQUIRE(recorder.weave->handled_values.size() == 3);
    return lr.id;
}

/// `name` released from `giver` to a new offer of `taker`'s, as `kind`.
Released released_to(Kernel& giver, Kernel& taker, const std::string& name,
                     ReleaseKind kind = ReleaseKind::Move) {
    const AdoptionOffer offer = taker.offer_adoption();
    REQUIRE(offer.valid());
    Released r;
    std::string why;
    const bool made = kind == ReleaseKind::Move ? giver.release(name, offer, &r, &why)
                                                : giver.copy(name, offer, &r, &why);
    REQUIRE_MESSAGE(made, why);
    REQUIRE(r.valid());
    return r;
}

bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

std::string named(const Kernel& k) { return "Kernel " + std::to_string(k.identity()); }

/// A probe that asks through the ask door, and accepts its answer and its ending.
Registered asker(Switchboard& bus) {
    return register_probe(bus, {pong_schema(), schema_of<AskEnded>()});
}

std::size_t heard(const Registered& probe, const std::string& shape) {
    return static_cast<std::size_t>(std::count(probe.weave->handled_names.begin(),
                                               probe.weave->handled_names.end(), shape));
}

/// The seqs of the Pings delivered to `to` on `bus` from here on, in their order.
struct DeliveredPings {
    std::vector<std::int64_t> seqs;
    ObserverId id = 0;
    DeliveredPings(Switchboard& bus, const WeaveId& to) {
        id = bus.add_observer([this, &to](const BusEvent& e) {
            if (e.kind == EventKind::Delivered && e.target == to && e.schema_name == "Ping" &&
                e.payload != nullptr) {
                seqs.push_back(e.payload->get("seq")->as_int());
            }
        });
    }
};

} // namespace

TEST_SUITE("adoption") {

// ---- the hand-over itself --------------------------------------------------------------------

TEST_CASE("a weave released to an offer is adopted by its maker as it is, its count and role "
          "kept") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    const WeaveId was = loaded_at_three(giver_bus, giver);

    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    Released r = released_to(giver, kernel, "t");
    CHECK(r.name() == "t");
    CHECK(r.giver() == giver.identity());
    CHECK(r.kind() == ReleaseKind::Move);
    // Releasing changes nothing on the giver's bus: it serves there until it is adopted.
    CHECK(giver.is_loaded("t"));
    CHECK(giver_bus.roles_of(was) == std::vector<std::string>{"counter"});

    LoadResult lr = kernel.adopt(std::move(r));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    CHECK_FALSE(r.valid()); // spent
    CHECK_FALSE(giver.is_loaded("t"));
    CHECK(giver_bus.roles_of(was).empty());
    CHECK(kernel.is_loaded("t"));
    CHECK(bus.roles_of(lr.id) == std::vector<std::string>{"counter"});
    // The count it reached under the giver, never made again or revived.
    CHECK(count_of(bus, lr.id) == 3);
    Registered recorder = register_probe(bus, {pong_schema()});
    bus.send(lr.id, Message(ping(7), WeaveId{}, recorder.id));
    bus.drain_until_idle();
    CHECK(count_of(bus, lr.id) == 4);
    REQUIRE(recorder.weave->handled_values.size() == 1);
    CHECK(recorder.weave->handled_values.back() == 7);
    CHECK(kernel.unload("t"));
}

TEST_CASE("a weave released as a copy is a new instance revived from its state, and the original "
          "runs on") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    const WeaveId original = loaded_at_three(giver_bus, giver);

    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    LoadResult lr = kernel.adopt(released_to(giver, kernel, "t", ReleaseKind::Copy));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    CHECK(giver.is_loaded("t"));
    CHECK(giver_bus.roles_of(original) == std::vector<std::string>{"counter"});
    CHECK(bus.roles_of(lr.id) == std::vector<std::string>{"counter"});
    CHECK(count_of(bus, lr.id) == 3);

    // Two weaves from here on, each counting its own deliveries.
    bus.send(lr.id, Message(ping(1)));
    bus.drain_until_idle();
    CHECK(count_of(bus, lr.id) == 4);
    CHECK(count_of(giver_bus, original) == 3);
    giver_bus.send(original, Message(ping(1)));
    giver_bus.drain_until_idle();
    CHECK(count_of(giver_bus, original) == 4);
}

TEST_CASE("an adoption the adopter's policy refuses leaves the weave on its giver, whole and "
          "serving") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    const WeaveId was = loaded_at_three(giver_bus, giver);

    Switchboard bus;
    Kernel refusing(bus); // a Kernel nobody told whom to admit admits nothing
    Released r = released_to(giver, refusing, "t");
    LoadResult refused = refusing.adopt(std::move(r));
    CHECK_FALSE(refused.ok);
    CHECK(has(refused.error, "admission refused"));
    CHECK_FALSE(refusing.is_loaded("t"));
    CHECK(r.valid()); // the release is as it was

    CHECK(giver.is_loaded("t"));
    giver_bus.send(was, Message(ping(1)));
    giver_bus.drain_until_idle();
    CHECK(count_of(giver_bus, was) == 4);
}

TEST_CASE("a weave whose file was rebuilt since it loaded is refused adoption, its giver keeping "
          "it") {
    namespace fs = std::filesystem;
    const fs::path dir = fs::path(ZEN_SO_WEAVE).parent_path() / "adoption_rebuilt";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const fs::path at = dir / fs::path(ZEN_SO_WEAVE).filename();
    fs::copy_file(ZEN_SO_WEAVE, at);

    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    LoadResult t = giver.load("t", at.string());
    REQUIRE_MESSAGE(t.ok, t.error);
    // Another build at the path, as a build leaves it: on Windows the held library can only be
    // moved aside first.
#if defined(_WIN32)
    fs::path aside = at;
    aside += ".aside";
    fs::rename(at, aside);
#else
    fs::remove(at);
#endif
    fs::copy_file(ZEN_SO_WEAVE_B, at);

    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    Released r = released_to(giver, kernel, "t");
    LoadResult refused = kernel.adopt(std::move(r));
    CHECK_FALSE(refused.ok);
    // POSIX opens the new file from a private copy, whose code is not the weave's; Windows will
    // not open another file under a path it holds a module for.
#if defined(_WIN32)
    CHECK(has(refused.error, "open failed"));
#else
    CHECK(has(refused.error, "its code is elsewhere"));
#endif
    CHECK_FALSE(kernel.is_loaded("t"));
    CHECK(giver.is_loaded("t"));
}

TEST_CASE("a kernel refuses to adopt under a name it holds, and the weave stays its giver's") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    loaded_at_three(giver_bus, giver);

    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    LoadResult held = kernel.load("t", ZEN_SO_WEAVE_B);
    REQUIRE_MESSAGE(held.ok, held.error);
    Released r = released_to(giver, kernel, "t");
    LoadResult twice = kernel.adopt(std::move(r));
    CHECK_FALSE(twice.ok);
    CHECK(twice.error == "already loaded: t");
    CHECK(kernel.weave_id("t") == held.id);
    CHECK(giver.is_loaded("t"));
}

TEST_CASE("release refuses a name the kernel does not hold, and changes nothing") {
    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    const WeaveId id = loaded_at_three(bus, kernel);
    Switchboard other_bus;
    Kernel other(other_bus, fixture_admission());
    Released r;
    std::string why;
    CHECK_FALSE(kernel.release("nobody", other.offer_adoption(), &r, &why));
    CHECK(why == "not loaded: nobody");
    CHECK_FALSE(r.valid());
    CHECK(kernel.is_loaded("t"));
    CHECK(count_of(bus, id) == 3);
}

// ---- the security cases: one target, once ------------------------------------------------------

TEST_CASE("a release names the weave as it was: one reloaded or unloaded since is refused") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    loaded_at_three(giver_bus, giver);
    Switchboard bus;
    Kernel kernel(bus, fixture_admission());

    // New code behind the same id is another participant than the one released.
    Released r = released_to(giver, kernel, "t");
    const ReloadResult reloaded = giver.reload_from("t", ZEN_SO_PONG_OFFSET);
    REQUIRE_MESSAGE(reloaded.reloaded, reloaded.error);
    LoadResult lr = kernel.adopt(std::move(r));
    CHECK_FALSE(lr.ok);
    CHECK(has(lr.error, "no longer runs the weave it released as 't'"));
    CHECK_FALSE(kernel.is_loaded("t"));
    CHECK(giver.is_loaded("t"));

    Released again = released_to(giver, kernel, "t");
    REQUIRE(giver.unload("t"));
    lr = kernel.adopt(std::move(again));
    CHECK_FALSE(lr.ok);
    CHECK(has(lr.error, "no longer runs the weave it released as 't'"));
    CHECK_FALSE(kernel.is_loaded("t"));
}

TEST_CASE("a release is adopted only by the kernel whose offer it names: another is refused by "
          "name") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    loaded_at_three(giver_bus, giver);
    Switchboard target_bus;
    Kernel target(target_bus, fixture_admission());
    Switchboard stranger_bus;
    Kernel stranger(stranger_bus, fixture_admission());

    Released r = released_to(giver, target, "t");
    LoadResult taken = stranger.adopt(std::move(r));
    CHECK_FALSE(taken.ok);
    CHECK(has(taken.error, named(target)));
    CHECK(has(taken.error, named(stranger)));
    CHECK_FALSE(stranger.is_loaded("t"));
    CHECK(r.valid());
    CHECK(giver.is_loaded("t"));

    LoadResult lr = target.adopt(std::move(r));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    CHECK(count_of(target_bus, lr.id) == 3);
}

TEST_CASE("an offer holds one release and is spent by one adoption: a second release to it is "
          "refused") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    loaded_at_three(giver_bus, giver);
    LoadResult u = giver.load("u", ZEN_SO_WEAVE_B);
    REQUIRE_MESSAGE(u.ok, u.error);
    Switchboard bus;
    Kernel kernel(bus, fixture_admission());

    const AdoptionOffer offer = kernel.offer_adoption();
    Released first;
    std::string why;
    REQUIRE_MESSAGE(giver.release("t", offer, &first, &why), why);
    Released second;
    CHECK_FALSE(giver.release("u", offer, &second, &why));
    CHECK(has(why, "already released"));
    CHECK_FALSE(second.valid());
    CHECK_FALSE(giver.copy("t", offer, &second, &why));

    LoadResult lr = kernel.adopt(std::move(first));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    // Spent: the offer names nothing to release to, and a release made before it was spent would
    // find it closed.
    CHECK_FALSE(giver.release("u", offer, &second, &why));
    CHECK(has(why, "not open"));
    CHECK_FALSE(kernel.withdraw_offer(offer));
    CHECK(giver.is_loaded("u"));
}

TEST_CASE("a guessed number, a withdrawn offer and a destroyed kernel's offer are refused") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    loaded_at_three(giver_bus, giver);
    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    Released r;
    std::string why;

    SUBCASE("the right kernel and a guessed number") {
        const AdoptionOffer real = kernel.offer_adoption();
        AdoptionOffer guessed{kernel.identity(), std::string(real.number.size(), '0')};
        CHECK_FALSE(giver.release("t", guessed, &r, &why));
        CHECK(has(why, "not open"));
        guessed.number = real.number.substr(0, real.number.size() - 1);
        CHECK_FALSE(giver.release("t", guessed, &r, &why));
        CHECK(has(why, "not open"));
    }
    SUBCASE("an offer withdrawn before the release, and one withdrawn after it") {
        const AdoptionOffer before = kernel.offer_adoption();
        REQUIRE(kernel.withdraw_offer(before));
        CHECK_FALSE(giver.release("t", before, &r, &why));
        CHECK(has(why, "not open"));
        const AdoptionOffer after = kernel.offer_adoption();
        REQUIRE_MESSAGE(giver.release("t", after, &r, &why), why);
        REQUIRE(kernel.withdraw_offer(after));
        LoadResult lr = kernel.adopt(std::move(r));
        CHECK_FALSE(lr.ok);
        CHECK(has(lr.error, "spent or withdrawn"));
        r = Released{}; // a release to a closed offer adopts nothing; let it go
    }
    SUBCASE("the offer of a kernel that is gone, which no later kernel can stand for") {
        AdoptionOffer stale;
        {
            Switchboard gone_bus;
            Kernel gone(gone_bus, fixture_admission());
            stale = gone.offer_adoption();
        }
        Switchboard later_bus;
        Kernel later(later_bus, fixture_admission());
        CHECK(later.identity() != stale.kernel);
        CHECK_FALSE(giver.release("t", stale, &r, &why));
        CHECK(has(why, "no Kernel in this process made the offer"));
    }
    CHECK_FALSE(r.valid());
    CHECK_FALSE(kernel.is_loaded("t"));
    CHECK(giver.is_loaded("t"));
}

TEST_CASE("a moved-from release adopts nothing, and the release it moved into still does") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    loaded_at_three(giver_bus, giver);
    Switchboard bus;
    Kernel kernel(bus, fixture_admission());

    Released r = released_to(giver, kernel, "t");
    Released kept = std::move(r);
    LoadResult empty = kernel.adopt(std::move(r));
    CHECK_FALSE(empty.ok);
    CHECK(has(empty.error, "nothing to adopt"));
    CHECK_FALSE(kernel.is_loaded("t"));
    CHECK(giver.is_loaded("t"));
    LoadResult lr = kernel.adopt(std::move(kept));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    LoadResult again = kernel.adopt(std::move(kept));
    CHECK_FALSE(again.ok);
    CHECK(has(again.error, "nothing to adopt"));
}

TEST_CASE("what an adopted weave may say is its adopter's policy's: a speech its giver allowed is "
          "refused there") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission()); // every send allowed; its Pongs got through
    loaded_at_three(giver_bus, giver);

    Switchboard bus;
    Kernel kernel(bus, [](const AdmissionRequest&) {
        return AdmissionVerdict::admit(Grant{}, "this host lets an adopted weave say nothing");
    });
    LoadResult lr = kernel.adopt(released_to(giver, kernel, "t"));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    Registered recorder = register_probe(bus, {pong_schema()});
    std::vector<RefusalReason> refused;
    bus.add_observer([&](const BusEvent& e) {
        if (e.kind == EventKind::Refused && e.sender == lr.id && e.schema_name == "Pong") {
            refused.push_back(e.refusal.reason);
        }
    });
    bus.send(lr.id, Message(ping(8), WeaveId{}, recorder.id));
    bus.drain_until_idle();
    CHECK(count_of(bus, lr.id) == 4); // it heard the Ping
    CHECK(recorder.weave->handled_values.empty());
    CHECK(refused == std::vector<RefusalReason>{RefusalReason::CapabilityDenied});
}

TEST_CASE("a weave one of whose roles is held on the adopter is refused whole, and its weave, "
          "roles and queue stay the giver's") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    const WeaveId was = loaded_at_three(giver_bus, giver);
    giver_bus.send(was, Message(ping(1)));
    giver_bus.send_to_role("counter", Message(ping(1)));
    const std::size_t waiting = giver_bus.pending();
    REQUIRE(waiting == 2);

    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    const WeaveId holder = bus.register_weave(
        std::make_unique<ProbeWeave>(std::vector<std::shared_ptr<const Schema>>{ping_schema()}),
        Grant{}, "counter");
    Released r = released_to(giver, kernel, "t");
    LoadResult refused = kernel.adopt(std::move(r));
    CHECK_FALSE(refused.ok);
    CHECK(has(refused.error, "'counter'"));
    CHECK(r.valid());
    CHECK_FALSE(kernel.is_loaded("t"));
    CHECK(bus.role_holder("counter") == holder);

    CHECK(giver.is_loaded("t"));
    CHECK(giver_bus.roles_of(was) == std::vector<std::string>{"counter"});
    CHECK(giver_bus.pending() == waiting);
    giver_bus.drain_until_idle();
    CHECK(count_of(giver_bus, was) == 5);
}

TEST_CASE("the adopter's host publishes one loom.kernel.Adopted, from no sender, naming the weave, "
          "its roles, its giver and the kind") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    loaded_at_three(giver_bus, giver);
    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    Registered listener = register_probe(bus, {schema_of<Adopted>()});
    std::vector<Adopted> said;
    std::vector<WeaveId> from;
    listener.weave->on_handle = [&](const Message& in, Bus&, ProbeWeave&) {
        said.push_back(from_value<Adopted>(in.payload));
        from.push_back(in.sender);
    };

    LoadResult lr = kernel.adopt(released_to(giver, kernel, "t"));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    bus.drain_until_idle();
    REQUIRE(said.size() == 1);
    CHECK(said[0].name == "t");
    CHECK(said[0].roles == std::vector<std::string>{"counter"});
    CHECK(said[0].giver == std::to_string(giver.identity()));
    CHECK(said[0].kind == "move");
    CHECK_FALSE(from[0].valid());
}

TEST_CASE("a weave publishing loom.kernel.Adopted itself is refused, whatever its grant") {
    Switchboard bus;
    Registered listener = register_probe(bus, {schema_of<Adopted>()});
    Registered speaker = register_probe(bus, {tick_schema()}); // granted every send there is
    speaker.weave->on_handle = [](const Message&, Bus& b, ProbeWeave&) {
        (void)b.publish(Message(to_value(Adopted{"t", {"counter"}, "1", "move"})));
    };
    std::vector<RefusalReason> refused;
    bus.add_observer([&](const BusEvent& e) {
        if (e.kind == EventKind::Refused && e.schema_name == kAdoptedShape) {
            refused.push_back(e.refusal.reason);
        }
    });
    bus.send(speaker.id, Message(tick(1)));
    bus.drain_until_idle();
    CHECK(listener.weave->handled_names.empty());
    CHECK(refused == std::vector<RefusalReason>{RefusalReason::CapabilityDenied});
    // The host's own publication reaches it.
    bus.publish(Message(to_value(Adopted{"t", {"counter"}, "1", "move"})));
    bus.drain_until_idle();
    CHECK(listener.weave->handled_names.size() == 1);
}

// ---- what was in flight ------------------------------------------------------------------------

TEST_CASE("the envelopes waiting for a moved weave are delivered once, in order, on its adopter, "
          "and each is logged on its giver as moved") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    const WeaveId was = loaded_at_three(giver_bus, giver);
    std::vector<Ticket> waiting;
    waiting.push_back(giver_bus.send(was, Message(ping(10))));
    waiting.push_back(giver_bus.send(was, Message(ping(11))));
    waiting.push_back(giver_bus.send_to_role("counter", Message(ping(12))));
    waiting.push_back(giver_bus.send(was, Message(ping(13))));
    std::vector<std::string> logged;
    giver_bus.add_observer([&](const BusEvent& e) {
        if (e.kind == EventKind::Refused && e.schema_name == "Ping") {
            logged.push_back(e.refusal.message());
        }
    });

    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    WeaveId now{};
    DeliveredPings delivered(bus, now);
    LoadResult lr = kernel.adopt(released_to(giver, kernel, "t"));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    now = lr.id;

    const std::string where = "moved to " + named(kernel) + " as 't'";
    REQUIRE(logged.size() == 4);
    for (std::size_t i = 0; i < waiting.size(); ++i) {
        const DeliveryOutcome o = giver_bus.outcome(waiting[i]);
        CHECK(o.disposition == Disposition::Refused);
        CHECK(o.refusal.message() == where);
        CHECK(logged[i] == where);
    }
    CHECK(giver_bus.pending() == 0);
    REQUIRE_FALSE(giver.given_away().empty());
    const GivenAway& given = giver.given_away().back();
    CHECK(given.name == "t");
    CHECK(given.kind == ReleaseKind::Move);
    CHECK(given.to == kernel.identity());
    CHECK(given.seqs == std::vector<std::uint64_t>{waiting[0].seq, waiting[1].seq,
                                                   waiting[2].seq, waiting[3].seq});

    bus.drain_until_idle();
    CHECK(delivered.seqs == std::vector<std::int64_t>{10, 11, 12, 13});
    CHECK(count_of(bus, lr.id) == 7);
    giver_bus.drain_until_idle();
    CHECK(delivered.seqs.size() == 4);
}

TEST_CASE("a copy is given each envelope waiting for its original, and the original keeps its "
          "own") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    const WeaveId original = loaded_at_three(giver_bus, giver);
    std::vector<Ticket> waiting;
    waiting.push_back(giver_bus.send(original, Message(ping(20))));
    waiting.push_back(giver_bus.send_to_role("counter", Message(ping(21))));
    DeliveredPings at_original(giver_bus, original);

    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    WeaveId copy_id{};
    DeliveredPings at_copy(bus, copy_id);
    LoadResult lr = kernel.adopt(released_to(giver, kernel, "t", ReleaseKind::Copy));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    copy_id = lr.id;
    REQUIRE_FALSE(giver.given_away().empty());
    CHECK(giver.given_away().back().kind == ReleaseKind::Copy);
    CHECK(giver.given_away().back().seqs ==
          std::vector<std::uint64_t>{waiting[0].seq, waiting[1].seq});
    CHECK(giver_bus.pending() == 2);

    giver_bus.drain_until_idle();
    bus.drain_until_idle();
    CHECK(at_original.seqs == std::vector<std::int64_t>{20, 21});
    CHECK(at_copy.seqs == std::vector<std::int64_t>{20, 21});
    CHECK(giver_bus.outcome(waiting[0]).disposition == Disposition::Delivered);
    CHECK(count_of(giver_bus, original) == 5);
    CHECK(count_of(bus, lr.id) == 5);
}

TEST_CASE("an ask waiting for a moved weave reaches it on its adopter as a plain send, and its "
          "asker is told once that it ended") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    const WeaveId was = loaded_at_three(giver_bus, giver);
    Registered p = asker(giver_bus);
    const Ticket asked = giver_bus.ask_as(p.id, {}, was, {}, Message(ping(4)));
    REQUIRE(asked.valid());

    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    LoadResult lr = kernel.adopt(released_to(giver, kernel, "t"));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    bus.drain_until_idle();
    giver_bus.drain_until_idle();
    CHECK(count_of(bus, lr.id) == 4);
    CHECK(heard(p, AskEnded::zen_name) == 1);
    CHECK(heard(p, "Pong") == 0);
    giver_bus.drain_until_idle();
    CHECK(heard(p, AskEnded::zen_name) == 1);
}

// ---- answer rights -----------------------------------------------------------------------------

TEST_CASE("an answer a moved weave kept cannot be spent on its adopter, and its asker is told once "
          "that the ask ended") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    LoadResult s = giver.load("s", ZEN_SO_DEFERS);
    REQUIRE_MESSAGE(s.ok, s.error);
    Registered p = asker(giver_bus);
    REQUIRE(giver_bus.ask_as(p.id, {}, s.id, {}, Message(ping(1))).valid());
    giver_bus.drain_until_idle();
    REQUIRE(steward_of(giver_bus, s.id).deferred == 1);

    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    // A right of the adopter's own under the same number, kept by another weave there: the moved
    // weave's number names it on the adopter's bus, and is still not the moved weave's.
    Registered other = register_probe(bus, {ping_schema()});
    other.weave->on_handle = [](const Message&, Bus& b, ProbeWeave& self) {
        self.pending = b.make_deferred_answer();
    };
    Registered other_asker = asker(bus);
    REQUIRE(bus.ask_as(other_asker.id, {}, other.id, {}, Message(ping(2))).valid());
    bus.drain_until_idle();
    REQUIRE(other.weave->pending.valid());

    LoadResult lr = kernel.adopt(released_to(giver, kernel, "s"));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    giver_bus.drain_until_idle();
    CHECK(heard(p, AskEnded::zen_name) == 1);

    bus.send(lr.id, Message(greet("spend it")));
    bus.drain_until_idle();
    CHECK(steward_of(bus, lr.id).spent == 0);
    CHECK(heard(other_asker, "Pong") == 0);
    giver_bus.drain_until_idle();
    CHECK(heard(p, "Pong") == 0);
    CHECK(heard(p, AskEnded::zen_name) == 1);
}

TEST_CASE("a copy cannot spend its original's kept answer, and the original's is still good") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    LoadResult s = giver.load("s", ZEN_SO_DEFERS);
    REQUIRE_MESSAGE(s.ok, s.error);
    Registered p = asker(giver_bus);
    REQUIRE(giver_bus.ask_as(p.id, {}, s.id, {}, Message(ping(1))).valid());
    giver_bus.drain_until_idle();
    REQUIRE(steward_of(giver_bus, s.id).deferred == 1);

    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    // As for a move: a right of the adopter's own under the same number, kept by another weave.
    Registered other = register_probe(bus, {ping_schema()});
    other.weave->on_handle = [](const Message&, Bus& b, ProbeWeave& self) {
        self.pending = b.make_deferred_answer();
    };
    Registered other_asker = asker(bus);
    REQUIRE(bus.ask_as(other_asker.id, {}, other.id, {}, Message(ping(2))).valid());
    bus.drain_until_idle();
    REQUIRE(other.weave->pending.valid());

    LoadResult lr = kernel.adopt(released_to(giver, kernel, "s", ReleaseKind::Copy));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    CHECK(steward_of(bus, lr.id).deferred == 1); // it believes it holds the right
    bus.send(lr.id, Message(greet("spend it")));
    bus.drain_until_idle();
    CHECK(steward_of(bus, lr.id).spent == 0);
    CHECK(heard(other_asker, "Pong") == 0);

    giver_bus.send(s.id, Message(greet("spend it")));
    giver_bus.drain_until_idle();
    CHECK(steward_of(giver_bus, s.id).spent == 1);
    CHECK(heard(p, "Pong") == 1);
    CHECK(heard(p, AskEnded::zen_name) == 0);
}

TEST_CASE("a moved weave is told on its adopter that an ask a respondent kept ended, and the late "
          "answer is logged on its giver as moved") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    LoadResult a = giver.load("a", ZEN_SO_ASK_PROBE, "asker");
    REQUIRE_MESSAGE(a.ok, a.error);
    Registered keeper =
        register_probe(giver_bus, {schema_of<asking::AskQuestion>(), tick_schema()});
    bool spent = true;
    keeper.weave->on_handle = [&spent](const Message& in, Bus& b, ProbeWeave& self) {
        if (in.payload.schema().name() == asking::AskQuestion::zen_name) {
            self.pending = b.make_deferred_answer();
        } else {
            spent = b.spend_deferred(self.pending, Message(to_value(asking::AskReply{7}))).valid();
        }
    };
    const auto respondent = static_cast<std::int64_t>(keeper.id.value);
    giver_bus.send(a.id, Message(to_value(asking::AskKick{0, respondent, "", "", 1, 9})));
    giver_bus.drain_until_idle();
    REQUIRE(keeper.weave->pending.valid());
    const std::int64_t ticket =
        from_value<asking::AskHeard>(giver_bus.weave(a.id)->snapshot()).ticket;
    REQUIRE(ticket != 0);

    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    LoadResult lr = kernel.adopt(released_to(giver, kernel, "a"));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    bus.drain_until_idle();
    asking::AskHeard told = from_value<asking::AskHeard>(bus.weave(lr.id)->snapshot());
    CHECK(told.endings == 1);
    CHECK(told.reason == "RespondentRemoved");
    CHECK(told.ended_attempt == ticket);

    std::vector<std::string> logged;
    giver_bus.add_observer([&](const BusEvent& e) {
        if (e.kind == EventKind::Refused && e.sender == keeper.id) {
            logged.push_back(e.refusal.message());
        }
    });
    giver_bus.send(keeper.id, Message(tick(1)));
    giver_bus.drain_until_idle();
    bus.drain_until_idle();
    CHECK_FALSE(spent);
    CHECK(logged == std::vector<std::string>{"the asker moved to " + named(kernel) + " as 'a'"});
    told = from_value<asking::AskHeard>(bus.weave(lr.id)->snapshot());
    CHECK(told.endings == 1);
    CHECK(told.answers == 0);
}

// ---- between turns only ------------------------------------------------------------------------

TEST_CASE("a weave is not released from inside its own handler, nor while its bus is dispatching, "
          "and serves on") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    LoadResult t = giver.load("t", ZEN_SO_CALL_CALLER, "caller");
    REQUIRE_MESSAGE(t.ok, t.error);
    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    Released r;
    std::vector<std::string> refusals;
    const auto try_release = [&] {
        std::string why;
        if (giver.release("t", kernel.offer_adoption(), &r, &why)) {
            refusals.push_back("released");
        } else {
            refusals.push_back(why);
        }
    };
    // Every call a handler makes is told on the tap inside that handler (MSG-14), so this runs
    // while the weave's own handler does.
    giver_bus.add_observer([&](const BusEvent& e) {
        if (e.kind == EventKind::Called && e.sender == t.id) {
            try_release();
        }
    });
    Registered other = register_probe(giver_bus, {tick_schema()});
    other.weave->on_handle = [&](const Message&, Bus&, ProbeWeave&) { try_release(); };

    giver_bus.send(t.id, Message(to_value(calling::CallKnock{"nobody.home", 1, 2})));
    giver_bus.send(other.id, Message(tick(1)));
    giver_bus.drain_until_idle();
    REQUIRE(refusals.size() == 2);
    for (const std::string& why : refusals) {
        CHECK(has(why, "dispatching"));
    }
    r = Released{}; // whatever a release held goes here, while the weave is still its giver's

    // It is the giver's, whole: it serves on, and between turns it is released.
    giver_bus.send(t.id, Message(to_value(calling::CallKnock{"nobody.home", 1, 2})));
    giver_bus.drain_until_idle();
    CHECK(from_value<calling::CallHeard>(giver_bus.weave(t.id)->snapshot()).knocks == 2);
    CHECK(giver.is_loaded("t"));
}

TEST_CASE("a weave is not adopted from inside its own handler, nor while either bus is "
          "dispatching, and serves on where it is") {
    Switchboard giver_bus;
    Kernel giver(giver_bus, fixture_admission());
    LoadResult t = giver.load("t", ZEN_SO_CALL_CALLER, "caller");
    REQUIRE_MESSAGE(t.ok, t.error);
    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    Released r = released_to(giver, kernel, "t");
    std::vector<std::string> refusals;
    const auto try_adopt = [&] {
        LoadResult lr = kernel.adopt(std::move(r));
        refusals.push_back(lr.ok ? std::string("adopted") : lr.error);
    };
    // Inside the weave's own handler, as in the case above, and inside another weave's on the
    // adopter's bus.
    giver_bus.add_observer([&](const BusEvent& e) {
        if (e.kind == EventKind::Called && e.sender == t.id) {
            try_adopt();
        }
    });
    Registered on_adopter = register_probe(bus, {tick_schema()});
    on_adopter.weave->on_handle = [&](const Message&, Bus&, ProbeWeave&) { try_adopt(); };
    giver_bus.send(t.id, Message(to_value(calling::CallKnock{"nobody.home", 1, 2})));
    giver_bus.drain_until_idle();
    bus.send(on_adopter.id, Message(tick(1)));
    bus.drain_until_idle();
    REQUIRE(refusals.size() == 2);
    CHECK(has(refusals[0], "giver's bus is dispatching"));
    CHECK(has(refusals[1], "this Kernel's bus is dispatching"));
    CHECK(r.valid());
    CHECK(giver.is_loaded("t"));
    CHECK_FALSE(kernel.is_loaded("t"));

    // Between turns it is adopted, and it serves there and only there.
    LoadResult lr = kernel.adopt(std::move(r));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    bus.send(lr.id, Message(to_value(calling::CallKnock{"nobody.home", 1, 2})));
    bus.drain_until_idle();
    CHECK(from_value<calling::CallHeard>(bus.weave(lr.id)->snapshot()).knocks == 2);
    CHECK_FALSE(giver.is_loaded("t"));
    CHECK(giver_bus.weave(t.id) == nullptr);
}

} // TEST_SUITE
