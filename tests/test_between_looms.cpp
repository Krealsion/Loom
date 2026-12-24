// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Suite `between_looms`: a weave handed to a Kernel of another copy of Loom in this process, and
// back (KERN-06). The other copy is a library with a Loom of its own (other_loom/other_loom.h),
// reached through C alone, as a host's newer core is by the older one. What suite `adoption` holds
// of two Kernels of one copy is held here of two that share no object, and the door between them
// is given what no Loom would say.

#include "other_loom/other_loom.h"
#include "switchboard_fixtures.hpp"
#include "weavelib/ask_protocol.hpp"
#include "weavelib/made_protocol.hpp"

#include <zen/gate.hpp>
#include <zen/kernel/adopted.hpp>
#include <zen/kernel/kernel.hpp>
#include <zen/serialize.hpp>
#include <zen/weave.hpp>
#include <zen/weave/ask_ended.hpp>

#include <doctest.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

using namespace loom;
using namespace sbfx;

namespace {

/// The library with the other copy of Loom, open while a case holds it.
class OtherImage {
public:
    OtherImage() {
#if defined(_WIN32)
        library_ = ::LoadLibraryA(ZEN_TEST_OTHER_LOOM);
        REQUIRE(library_ != nullptr);
        const auto get = reinterpret_cast<OtherLoomFn>(
            reinterpret_cast<void*>(::GetProcAddress(library_, "zen_test_other_loom")));
#else
        library_ = ::dlopen(ZEN_TEST_OTHER_LOOM, RTLD_NOW | RTLD_LOCAL);
        REQUIRE_MESSAGE(library_ != nullptr, ::dlerror());
        const auto get = reinterpret_cast<OtherLoomFn>(::dlsym(library_, "zen_test_other_loom"));
#endif
        REQUIRE(get != nullptr);
        api = get();
    }
    ~OtherImage() { close(); }
    OtherImage(const OtherImage&) = delete;
    OtherImage& operator=(const OtherImage&) = delete;

    void close() {
        if (library_ != nullptr) {
#if defined(_WIN32)
            ::FreeLibrary(library_);
#else
            ::dlclose(library_);
#endif
        }
        library_ = nullptr;
        api = nullptr;
    }

    const OtherLoomApi* api = nullptr;

private:
#if defined(_WIN32)
    HMODULE library_ = nullptr;
#else
    void* library_ = nullptr;
#endif
};

/// A bus and a Kernel of the other copy.
class Other {
public:
    explicit Other(OtherImage& image, int speaks = 1) : api(image.api), o(api->make(speaks)) {}
    ~Other() { gone(); }
    Other(const Other&) = delete;
    Other& operator=(const Other&) = delete;
    void gone() {
        if (o != nullptr) {
            api->drop(o);
        }
        o = nullptr;
    }

    std::string offer() const { return said([this](OtherWords* w) { api->offer(o, w); }); }
    /// "" when it took it, else why not.
    std::string adopts(const ZenHandOver* door) const {
        OtherWords why{};
        return api->adopt(o, door, &why) != 0 ? std::string() : std::string(why.text);
    }
    void loads_at_three(const char* name = "t") const {
        OtherWords why{};
        REQUIRE_MESSAGE(api->load(o, name, ZEN_SO_WEAVE, "counter", &why) != 0, why.text);
        for (int i = 0; i < 3; ++i) {
            api->ping(o, name, 1);
        }
        api->turn(o);
        REQUIRE(api->count(o, name) == 3);
    }
    const ZenHandOver* releases(const std::string& offer, bool copy = false,
                                std::string* why = nullptr) const {
        OtherWords words{};
        const ZenHandOver* door = api->release(o, "t", offer.c_str(), copy ? 1 : 0, &words);
        if (why != nullptr) {
            *why = words.text;
        } else {
            REQUIRE_MESSAGE(door != nullptr, words.text);
        }
        return door;
    }
    static std::string said(const std::function<void(OtherWords*)>& ask) {
        OtherWords w{};
        ask(&w);
        return w.text;
    }

    const OtherLoomApi* api;
    OtherLoom* o;
};

std::int64_t count_of(Switchboard& bus, WeaveId id) {
    Admission a = admit(parse(bus.snapshot_bytes(id)), counter_schema());
    REQUIRE(a.ok());
    return a.value().get("count")->as_int();
}

/// A bus and a Kernel of this copy, with the plain fixture at count 3 as `t`, role `counter`.
struct Here {
    Switchboard bus;
    Kernel kernel{bus, fixture_admission()};
    WeaveId t{};

    explicit Here(bool loaded = true) {
        if (!loaded) {
            return;
        }
        const LoadResult lr = kernel.load("t", ZEN_SO_WEAVE, "counter");
        REQUIRE_MESSAGE(lr.ok, lr.error);
        t = lr.id;
        for (int i = 0; i < 3; ++i) {
            bus.send(t, Message(ping(1)));
        }
        bus.drain_until_idle();
        REQUIRE(count_of(bus, t) == 3);
    }

    /// `name` released to `offer`, another copy's, in words.
    Released release(const std::string& offer, ReleaseKind kind = ReleaseKind::Move,
                     const std::string& name = "t") {
        Released r;
        std::string why;
        const AdoptionOffer to = AdoptionOffer::from_text(offer);
        const bool made = kind == ReleaseKind::Move ? kernel.release(name, to, &r, &why)
                                                    : kernel.copy(name, to, &r, &why);
        REQUIRE_MESSAGE(made, why);
        REQUIRE(r.between_looms() != nullptr);
        return r;
    }

    /// The weave is here as it was, and serves: one more Ping, one more counted.
    void check_kept(std::int64_t count) {
        REQUIRE(kernel.is_loaded("t"));
        CHECK(bus.roles_of(t) == std::vector<std::string>{"counter"});
        bus.drain_until_idle();
        REQUIRE(count_of(bus, t) == count);
        bus.send(t, Message(ping(1)));
        bus.drain_until_idle();
        CHECK(count_of(bus, t) == count + 1);
    }
};

bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

/// A door that answers from another one, with what a case puts in its place.
struct Forged {
    ZenHandOver door{};
    const ZenHandOver* real = nullptr;
    std::function<std::string(std::string)> release; ///< the release's bytes, changed
    std::function<std::string(std::string)> waiting;
    std::function<void(ZenRunningWeave*)> running;
    std::string refuses_take; ///< words, instead of letting go
    int opened = 0;
    int taken = 0;
    std::string asked_with; ///< the number it was last named

    explicit Forged(const ZenHandOver* from) : door(*from), real(from) {
        door.ctx = this;
        door.open = [](void* ctx, const char* number, ZenRunningWeave* at, ZenByteSink out,
                       ZenByteSink why) {
            auto* self = static_cast<Forged*>(ctx);
            ++self->opened;
            self->asked_with = number;
            std::string bytes;
            const ZenStatus st = self->real->open(self->real->ctx, number, at,
                                                  ZenByteSink{&bytes, &keep}, why);
            if (st == ZEN_OK) {
                write(out, self->release ? self->release(bytes) : bytes);
                if (self->running) {
                    self->running(at);
                }
            }
            return st;
        };
        door.take = [](void* ctx, const char* number, std::uint64_t to, const char* loom,
                       const char* where, ZenByteSink out, ZenByteSink why) {
            auto* self = static_cast<Forged*>(ctx);
            ++self->taken;
            if (!self->refuses_take.empty()) {
                write(why, self->refuses_take);
                return static_cast<ZenStatus>(ZEN_ERR_REFUSED);
            }
            std::string bytes;
            const ZenStatus st = self->real->take(self->real->ctx, number, to, loom, where,
                                                  ZenByteSink{&bytes, &keep}, why);
            if (st == ZEN_OK) {
                write(out, self->waiting ? self->waiting(bytes) : bytes);
            }
            return st;
        };
    }

    static void keep(void* ctx, const std::uint8_t* data, std::size_t len) {
        static_cast<std::string*>(ctx)->append(reinterpret_cast<const char*>(data), len);
    }
    static void write(ZenByteSink out, const std::string& bytes) {
        out.write(out.ctx, reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
    }
};

/// A release's bytes with one field put another way: the shape is spelled out here on purpose, so
/// a drift in the kernel's own definition of what crosses is a red case and not a silent one.
std::string with_field(const std::string& bytes, const char* field, Cell value) {
    static const auto shape =
        SchemaBuilder("loom.kernel.HandOverRelease", 1)
            .field("name", Kind::Text)
            .field("kind", Kind::Text)
            .field("path", Kind::Text)
            .list("roles", type_of(Kind::Text))
            .field("giver", Kind::Text)
            .field("loom", Kind::Text)
            .field("made_with", Kind::Bytes)
            .field("state", Kind::Bytes)
            .build();
    Admission a = admit(parse(bytes), shape);
    REQUIRE_MESSAGE(a.ok(), a.first_error().message());
    Value v = std::move(a).value();
    v.set(field, std::move(value));
    return serialize(v);
}

} // namespace

TEST_SUITE("between_looms") {

TEST_CASE("the library holds a copy of Loom of its own: its mark is another, and a Kernel of each "
          "may have the same identity") {
    OtherImage image;
    const std::string mark = Other::said([&](OtherWords* w) { image.api->mark(w); });
    CHECK(mark.size() == 16);
    CHECK(Kernel::loom_mark().size() == 16);
    CHECK(mark != Kernel::loom_mark());
    Other other(image);
    const AdoptionOffer theirs = AdoptionOffer::from_text(other.offer());
    REQUIRE(theirs.valid());
    CHECK(theirs.loom == mark);
}

TEST_CASE("an offer crosses as a line of text, and text that is none is an empty offer") {
    Here here(false);
    const AdoptionOffer offer = here.kernel.offer_adoption();
    REQUIRE(offer.valid());
    const AdoptionOffer read = AdoptionOffer::from_text(offer.text());
    CHECK(read.kernel == offer.kernel);
    CHECK(read.number == offer.number);
    CHECK(read.loom == Kernel::loom_mark());
    CHECK(AdoptionOffer{}.text().empty());
    const std::string good = offer.text();
    for (const std::string& bad :
         {std::string(), std::string("loom-adoption-offer:1:"), good + "0", good.substr(1),
          good.substr(0, good.size() - 1), std::string("loom-adoption-offer:2:") + good.substr(22),
          std::string("loom-adoption-offer:1:0123456789abcdef:0:") + offer.number,
          std::string("loom-adoption-offer:1:0123456789abcdef:-1:") + offer.number,
          std::string("loom-adoption-offer:1:0123456789abcdef:1 :") + offer.number}) {
        CAPTURE(bad);
        CHECK_FALSE(AdoptionOffer::from_text(bad).valid());
    }
}

// ---- the hand-over itself --------------------------------------------------------------------

TEST_CASE("a weave moves to a Kernel of another copy of Loom as it runs: none is made and none "
          "destroyed, and it serves on when its giver is gone") {
    OtherImage image;
    Other other(image);
    auto here = std::make_unique<Here>();
    const KernelLifetimeCounts before = kernel_lifetime_counts();
    const std::int64_t made = image.api->made();
    Released r = here->release(other.offer());
    CHECK(here->kernel.is_loaded("t")); // releasing changes nothing
    CHECK(other.adopts(r.between_looms()) == "");
    CHECK_FALSE(r.valid());
    CHECK(r.between_looms() == nullptr);
    CHECK_FALSE(here->kernel.is_loaded("t"));
    CHECK_FALSE(here->bus.role_holder("counter").valid());
    REQUIRE(image.api->holds(other.o, "t") != 0);
    CHECK(image.api->count(other.o, "t") == 3);

    r = Released{};
    here.reset(); // the giver's bus and Kernel
    CHECK(kernel_lifetime_counts().instances_created == before.instances_created);
    CHECK(kernel_lifetime_counts().instances_destroyed == before.instances_destroyed);
    CHECK(image.api->made() == made);
    image.api->ping(other.o, "t", 5);
    image.api->turn(other.o);
    CHECK(image.api->count(other.o, "t") == 4);
    const std::int64_t destroyed = image.api->destroyed();
    CHECK(image.api->unload(other.o, "t") != 0);
    CHECK(image.api->destroyed() == destroyed + 1); // its adopter's to end, once
}

TEST_CASE("a weave taken from another copy of Loom serves on once that copy's library is closed") {
    auto image = std::make_unique<OtherImage>();
    Here here(false);
    std::vector<Adopted> said;
    Registered listener = register_probe(here.bus, {schema_of<Adopted>()});
    listener.weave->on_handle = [&](const Message& in, Bus&, ProbeWeave&) {
        said.push_back(from_value<Adopted>(in.payload));
    };
    const std::string mark = Other::said([&](OtherWords* w) { image->api->mark(w); });
    WeaveId now{};
    {
        Other other(*image);
        other.loads_at_three();
        const LoadResult lr =
            here.kernel.adopt(other.releases(here.kernel.offer_adoption().text()));
        REQUIRE_MESSAGE(lr.ok, lr.error);
        now = lr.id;
        CHECK(image->api->holds(other.o, "t") == 0);
        CHECK(Other::said([&](OtherWords* w) { image->api->given(other.o, w); }) ==
              "t move " + std::to_string(here.kernel.identity()) + " " +
                  std::string(Kernel::loom_mark()) + " 0");
    }
    image.reset();
    here.bus.drain_until_idle();
    REQUIRE(said.size() == 1);
    CHECK(said[0].name == "t");
    CHECK(said[0].roles == std::vector<std::string>{"counter"});
    CHECK(has(said[0].giver, mark + "/"));
    CHECK(said[0].kind == "move");
    REQUIRE(here.kernel.taken_in().size() == 1);
    CHECK(here.kernel.taken_in()[0].loom == mark);
    CHECK(here.kernel.taken_in()[0].refused.empty());

    here.bus.send_to_role("counter", Message(ping(9)));
    here.bus.drain_until_idle();
    CHECK(count_of(here.bus, now) == 4);
    CHECK(here.kernel.unload("t"));
}

TEST_CASE("a weave goes to another copy of Loom and back with the value it was made with, and a "
          "reload there and here is made with it") {
    OtherImage image;
    Other other(image);
    Here here(false);
    const LoadResult lr = here.kernel.load("t", ZEN_SO_MADE, std::vector<std::string>{},
                                           Creation::of(to_value(made::MadeSetup{"north", 7})));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    Released r = here.release(other.offer());
    REQUIRE(other.adopts(r.between_looms()) == "");
    CHECK(image.api->reload(other.o, "t", ZEN_SO_MADE) != 0);
    const LoadResult back = here.kernel.adopt(other.releases(here.kernel.offer_adoption().text()));
    REQUIRE_MESSAGE(back.ok, back.error);
    const std::optional<Value> with = here.kernel.made_with("t");
    REQUIRE(with.has_value());
    CHECK(serialize(*with) == serialize(to_value(made::MadeSetup{"north", 7})));
    CHECK(here.kernel.reload_from("t", ZEN_SO_MADE).reloaded);
}

TEST_CASE("a copy for another copy of Loom is a new instance revived from the original's state, "
          "with a duplicate of what waited, and the original runs on") {
    OtherImage image;
    Other other(image);
    Here here;
    here.bus.send(here.t, Message(ping(20)));
    here.bus.send_to_role("counter", Message(ping(21)));
    const std::int64_t made = image.api->made();
    Released r = here.release(other.offer(), ReleaseKind::Copy);
    REQUIRE(other.adopts(r.between_looms()) == "");
    CHECK(image.api->made() == made + 1);
    CHECK(here.bus.pending() == 2);
    image.api->turn(other.o);
    CHECK(image.api->count(other.o, "t") == 5);
    CHECK(Other::said([&](OtherWords* w) { image.api->pings(other.o, w); }) == "20 21");
    here.check_kept(5);
}

// ---- one target, once ------------------------------------------------------------------------

TEST_CASE("a release is taken only by the Kernel whose offer it names: a stranger in either copy "
          "of Loom is refused, and is not told what it is") {
    OtherImage image;
    Other other(image);
    Other stranger(image);
    Here here;
    Here beside(false);
    Released r = here.release(other.offer());
    Forged door(r.between_looms());
    CHECK(has(stranger.adopts(&door.door), "no offer that is open here"));
    LoadResult lr = beside.kernel.adopt(&door.door);
    CHECK_FALSE(lr.ok);
    CHECK(has(lr.error, "no offer that is open here"));
    CHECK(door.opened == 0); // it was not even asked, and so was told no number either
    lr = beside.kernel.adopt(std::move(r));
    CHECK_FALSE(lr.ok);
    CHECK(has(lr.error, "another copy of Loom"));

    // Asked by hand with another number, it says so and nothing of the weave.
    std::string told;
    std::string why;
    ZenRunningWeave running{sizeof(ZenRunningWeave), nullptr, nullptr};
    const std::string guess(32, '0');
    for (const char* number : {guess.c_str(), "", static_cast<const char*>(nullptr)}) {
        why.clear();
        CHECK(r.between_looms()->open(r.between_looms()->ctx, number, &running,
                                      ZenByteSink{&told, &Forged::keep},
                                      ZenByteSink{&why, &Forged::keep}) == ZEN_ERR_REFUSED);
        CHECK(told.empty());
        CHECK(running.instance == nullptr);
        CHECK(why == "the release is to another offer");
        CHECK(r.between_looms()->take(r.between_looms()->ctx, number, 1, "", "nowhere",
                                      ZenByteSink{&told, &Forged::keep},
                                      ZenByteSink{&why, &Forged::keep}) == ZEN_ERR_REFUSED);
    }
    here.check_kept(3);
    CHECK(other.adopts(r.between_looms()) == "");
}

TEST_CASE("an offer of another copy's holds one release and is spent by one adoption") {
    OtherImage image;
    Other other(image);
    Here here;
    const LoadResult u = here.kernel.load("u", ZEN_SO_WEAVE_B);
    REQUIRE_MESSAGE(u.ok, u.error);
    const std::string offer = other.offer();
    const AdoptionOffer to = AdoptionOffer::from_text(offer);
    Released first = here.release(offer);
    Released second;
    std::string why;
    CHECK_FALSE(here.kernel.release("u", to, &second, &why));
    CHECK(has(why, "already released to that offer"));
    first = Released{}; // dropped unadopted, it frees the offer
    REQUIRE(here.kernel.release("u", to, &second, &why));
    REQUIRE(other.adopts(second.between_looms()) == "");

    // Spent: this copy cannot know it, and the adoption says so.
    Released late;
    REQUIRE(here.kernel.release("t", to, &late, &why));
    CHECK(has(other.adopts(late.between_looms()), "no offer that is open here"));
    here.check_kept(3);
    CHECK(other.adopts(nullptr) == "nothing to adopt: there is no release");
}

TEST_CASE("a guessed number, a withdrawn offer and a gone Kernel's offer of another copy's adopt "
          "nothing, and the weave stays") {
    OtherImage image;
    Other other(image);
    Here here;
    const std::string offer = other.offer();
    AdoptionOffer guess = AdoptionOffer::from_text(offer);
    guess.number = std::string(32, 'a');
    {
        Released r = here.release(guess.text());
        CHECK(has(other.adopts(r.between_looms()), "no offer that is open here"));
    }
    {
        Released r = here.release(offer);
        CHECK(image.api->withdraw(other.o, offer.c_str()) != 0);
        CHECK(has(other.adopts(r.between_looms()), "no offer that is open here"));
    }
    {
        Other gone(image);
        Released r = here.release(gone.offer());
        gone.gone();
        CHECK(has(other.adopts(r.between_looms()), "no offer that is open here"));
    }
    Released r;
    std::string why;
    CHECK_FALSE(here.kernel.release("t", AdoptionOffer{0, "", "0123456789abcdef"}, &r, &why));
    CHECK(why == "the offer is empty");
    // Its number, put as this copy's own: this copy asks its own Kernels, and finds none.
    AdoptionOffer mine = AdoptionOffer::from_text(other.offer());
    mine.loom.clear();
    CHECK_FALSE(here.kernel.release("t", mine, &r, &why));
    here.check_kept(3);
}

TEST_CASE("a release names the weave as it was: reloaded or unloaded since, or its giver gone, it "
          "is refused in another copy of Loom") {
    OtherImage image;
    Other other(image);
    Here here;
    Released r = here.release(other.offer());
    REQUIRE(here.kernel.reload_from("t", ZEN_SO_WEAVE_B).reloaded);
    CHECK(has(other.adopts(r.between_looms()), "no longer runs the weave it released as 't'"));
    here.check_kept(3);
    r = here.release(other.offer());
    here.kernel.unload("t");
    CHECK(has(other.adopts(r.between_looms()), "no longer runs the weave it released as 't'"));

    auto soon_gone = std::make_unique<Here>();
    Released of_the_gone = soon_gone->release(other.offer());
    soon_gone.reset();
    CHECK(has(other.adopts(of_the_gone.between_looms()), "is gone"));
    CHECK(image.api->holds(other.o, "t") == 0);
}

// ---- whole or not at all ---------------------------------------------------------------------

TEST_CASE("an adopter in another copy of Loom that refuses, by its policy, a name or a role it "
          "holds, leaves the weave, its role and its queue the giver's") {
    OtherImage image;
    Here here;
    here.bus.send(here.t, Message(ping(1)));
    here.bus.send_to_role("counter", Message(ping(1)));
    const auto refused_by = [&](Other& other) {
        Released r = here.release(other.offer());
        const std::string why = other.adopts(r.between_looms());
        CHECK(r.valid());
        CHECK(here.bus.pending() == 2);
        CHECK(here.kernel.is_loaded("t"));
        return why;
    };
    Other strict(image, 2);
    CHECK(has(refused_by(strict), "admits nothing"));
    CHECK(image.api->holds(strict.o, "t") == 0);
    Other holder(image);
    CHECK(image.api->hold_role(holder.o, "counter") != 0);
    CHECK(has(refused_by(holder), "'counter'"));
    CHECK(image.api->holds(holder.o, "t") == 0);
    Other namesake(image);
    OtherWords why{};
    REQUIRE(image.api->load(namesake.o, "t", ZEN_SO_WEAVE_B, "elsewhere", &why) != 0);
    CHECK(refused_by(namesake) == "already loaded: t");
    CHECK(image.api->count(namesake.o, "t") == 0);
    here.check_kept(5);
}

TEST_CASE("what a weave may say in another copy of Loom is that adopter's policy's") {
    OtherImage image;
    Other silent(image, 0);
    Here here;
    Released r = here.release(silent.offer());
    REQUIRE(silent.adopts(r.between_looms()) == "");
    image.api->ask(silent.o, "t", 4);
    image.api->turn(silent.o);
    CHECK(image.api->count(silent.o, "t") == 4); // it heard the Ping
    CHECK(Other::said([&](OtherWords* w) { image.api->asked(silent.o, w); }) == "AskEnded");
}

TEST_CASE("a giver in another copy of Loom that keeps the weave after all leaves nothing of it on "
          "the adopter, and the offer good") {
    OtherImage image;
    Other other(image);
    other.loads_at_three();
    Here here(false);
    const AdoptionOffer offer = here.kernel.offer_adoption();
    const ZenHandOver* door = other.releases(offer.text());
    Forged forged(door);
    forged.refuses_take = "I changed my mind";
    const LoadResult lr = here.kernel.adopt(&forged.door);
    CHECK_FALSE(lr.ok);
    CHECK(lr.error == "the giver kept it: I changed my mind");
    CHECK(forged.taken == 1);
    CHECK_FALSE(here.kernel.is_loaded("t"));
    CHECK_FALSE(here.bus.role_holder("counter").valid());
    CHECK(here.kernel.taken_in().empty());
    image.api->ping(other.o, "t", 1);
    image.api->turn(other.o);
    CHECK(image.api->count(other.o, "t") == 4);
    const LoadResult again = here.kernel.adopt(door);
    REQUIRE_MESSAGE(again.ok, again.error);
    CHECK(count_of(here.bus, again.id) == 4);
}

// ---- what was in flight ------------------------------------------------------------------------

TEST_CASE("the envelopes waiting for a weave are delivered once, in order, in the other copy of "
          "Loom, and each is logged on its giver as moved there") {
    OtherImage image;
    Other other(image);
    Here here;
    std::vector<Ticket> waiting;
    waiting.push_back(here.bus.send(here.t, Message(ping(10))));
    waiting.push_back(here.bus.send_to_role("counter", Message(ping(11))));
    // One of a shape the weave does not accept has nothing to be read by there: it stays, and is
    // refused here as it would have been.
    const Ticket unread = here.bus.send(here.t, Message(tick(1)));
    waiting.push_back(here.bus.send(here.t, Message(ping(12))));
    const std::string offer = other.offer();
    Released r = here.release(offer);
    REQUIRE(other.adopts(r.between_looms()) == "");
    const std::string where = "moved to Kernel " +
                              std::to_string(AdoptionOffer::from_text(offer).kernel) +
                              " of another copy of Loom as 't'";
    for (const Ticket& each : waiting) {
        const DeliveryOutcome o = here.bus.outcome(each);
        CHECK(o.disposition == Disposition::Refused);
        CHECK(o.refusal.message() == where);
    }
    here.bus.drain_until_idle();
    CHECK(here.bus.outcome(unread).disposition == Disposition::Refused);
    CHECK_FALSE(has(here.bus.outcome(unread).refusal.message(), "moved"));
    REQUIRE(here.kernel.given_away().size() == 1);
    const GivenAway& given = here.kernel.given_away()[0];
    CHECK(given.loom == AdoptionOffer::from_text(offer).loom);
    CHECK(given.to == AdoptionOffer::from_text(offer).kernel);
    CHECK(given.seqs == std::vector<std::uint64_t>{waiting[0].seq, waiting[1].seq, waiting[2].seq});
    image.api->turn(other.o);
    image.api->turn(other.o);
    CHECK(Other::said([&](OtherWords* w) { image.api->pings(other.o, w); }) == "10 11 12");
    CHECK(image.api->count(other.o, "t") == 6);
    CHECK(Other::said([&](OtherWords* w) { image.api->refused(other.o, w); }).empty());
}

TEST_CASE("an ask waiting for a weave that goes to another copy of Loom ends once for its asker, "
          "and reaches the weave as a plain send") {
    OtherImage image;
    Other other(image);
    other.loads_at_three();
    image.api->ask(other.o, "t", 4);
    Here here(false);
    const LoadResult lr = here.kernel.adopt(other.releases(here.kernel.offer_adoption().text()));
    REQUIRE_MESSAGE(lr.ok, lr.error);
    here.bus.drain_until_idle();
    image.api->turn(other.o);
    image.api->turn(other.o);
    CHECK(count_of(here.bus, lr.id) == 4);
    CHECK(Other::said([&](OtherWords* w) { image.api->asked(other.o, w); }) == "AskEnded");
}

TEST_CASE("a weave that kept an answer cannot spend it in another copy of Loom, and its asker is "
          "told once that the ask ended") {
    OtherImage image;
    Other other(image);
    Here here(false);
    const LoadResult s = here.kernel.load("t", ZEN_SO_DEFERS);
    REQUIRE_MESSAGE(s.ok, s.error);
    Registered p = register_probe(here.bus, {pong_schema(), schema_of<AskEnded>()});
    REQUIRE(here.bus.ask_as(p.id, {}, s.id, {}, Message(ping(1))).valid());
    here.bus.drain_until_idle();
    Released r = here.release(other.offer());
    REQUIRE(other.adopts(r.between_looms()) == "");
    here.bus.drain_until_idle();
    const std::string spend = serialize(greet("spend it"));
    REQUIRE(image.api->send(other.o, "t", reinterpret_cast<const std::uint8_t*>(spend.data()),
                            spend.size()) != 0);
    image.api->turn(other.o);
    here.bus.drain_until_idle();
    std::string state;
    REQUIRE(image.api->state(other.o, "t", ZenByteSink{&state, &Forged::keep}) != 0);
    // The deferring fixture's state (Counter v4), spelled out as suite `adoption` does.
    static const auto shape = SchemaBuilder("Counter", 4)
                                  .field("count", Kind::Int)
                                  .field("deferred", Kind::Int)
                                  .field("spent", Kind::Int)
                                  .field("token", Kind::Int)
                                  .build();
    Admission a = admit(parse(state), shape);
    REQUIRE(a.ok());
    CHECK(a.value().get("deferred")->as_int() == 1);
    CHECK(a.value().get("spent")->as_int() == 0);
    CHECK(p.weave->handled_names == std::vector<std::string>{AskEnded::zen_name});
}

TEST_CASE("a weave that goes to another copy of Loom is told there, once, that an ask a respondent "
          "kept ended") {
    OtherImage image;
    Other other(image);
    Here here(false);
    const LoadResult a = here.kernel.load("t", ZEN_SO_ASK_PROBE, "asker");
    REQUIRE_MESSAGE(a.ok, a.error);
    Registered keeper = register_probe(here.bus, {schema_of<asking::AskQuestion>()});
    keeper.weave->on_handle = [](const Message&, Bus& b, ProbeWeave& self) {
        self.pending = b.make_deferred_answer();
    };
    here.bus.send(a.id, Message(to_value(asking::AskKick{
                            0, static_cast<std::int64_t>(keeper.id.value), "", "", 1, 9})));
    here.bus.drain_until_idle();
    REQUIRE(keeper.weave->pending.valid());
    const std::int64_t ticket =
        from_value<asking::AskHeard>(here.bus.weave(a.id)->snapshot()).ticket;
    REQUIRE(ticket != 0);
    Released r = here.release(other.offer());
    REQUIRE(other.adopts(r.between_looms()) == "");
    image.api->turn(other.o);
    std::string state;
    REQUIRE(image.api->state(other.o, "t", ZenByteSink{&state, &Forged::keep}) != 0);
    Admission read = admit(parse(state), schema_of<asking::AskHeard>());
    REQUIRE(read.ok());
    const auto told = from_value<asking::AskHeard>(read.value());
    CHECK(told.endings == 1);
    CHECK(told.reason == "RespondentRemoved");
    CHECK(told.ended_attempt == ticket);
}

// ---- between turns only ------------------------------------------------------------------------

TEST_CASE("a weave does not go to another copy of Loom while either bus is dispatching") {
    OtherImage image;
    Other other(image);
    Here here;
    Released r = here.release(other.offer());
    struct Try {
        Other* other;
        const ZenHandOver* door;
        std::string why;
    } from{&other, r.between_looms(), {}};
    image.api->inside(
        other.o,
        [](void* ctx) {
            auto* t = static_cast<Try*>(ctx);
            t->why = t->other->adopts(t->door);
        },
        &from);
    CHECK(has(from.why, "this Kernel's bus is dispatching"));
    from.why.clear();
    Registered inside = register_probe(here.bus, {tick_schema()});
    inside.weave->on_handle = [&](const Message&, Bus&, ProbeWeave&) {
        from.why = other.adopts(from.door);
    };
    here.bus.send(inside.id, Message(tick(1)));
    here.bus.drain_until_idle();
    CHECK(has(from.why, "the giver's bus is dispatching"));
    here.check_kept(3);
    CHECK(other.adopts(r.between_looms()) == "");
}

// ---- a door that no Loom made ------------------------------------------------------------------

TEST_CASE("a door of another version, of a smaller size or without its slots is refused before it "
          "is called") {
    OtherImage image;
    Other other(image);
    other.loads_at_three();
    Here here(false);
    const ZenHandOver* door = other.releases(here.kernel.offer_adoption().text());
    Forged forged(door);
    const ZenHandOver good = forged.door;
    const auto refused = [&](const std::function<void(ZenHandOver&)>& change) {
        forged.door = good;
        change(forged.door);
        const LoadResult lr = here.kernel.adopt(&forged.door);
        CHECK_FALSE(lr.ok);
        CHECK(has(lr.error, "another version"));
    };
    refused([](ZenHandOver& d) { d.version = ZEN_HAND_OVER_VERSION + 1; });
    refused([](ZenHandOver& d) { d.version = 0; });
    refused([](ZenHandOver& d) { d.size = offsetof(ZenHandOver, take); });
    refused([](ZenHandOver& d) { d.size = 0; });
    refused([](ZenHandOver& d) { d.open = nullptr; });
    refused([](ZenHandOver& d) { d.take = nullptr; });
    CHECK(forged.opened == 0);
    // A later Loom's, with slots of its own appended, is read as far as this one knows.
    forged.door = good;
    forged.door.size += 64;
    CHECK(here.kernel.adopt(&forged.door).ok);
}

TEST_CASE("a release that says what no gate admits, names no weave, no kind or no instance, or "
          "another image than runs, is refused with nothing changed") {
    OtherImage image;
    Other other(image);
    other.loads_at_three();
    Here here(false);
    const ZenHandOver* door = other.releases(here.kernel.offer_adoption().text());
    Forged forged(door);
    const auto refused = [&](const char* why) {
        const LoadResult lr = here.kernel.adopt(&forged.door);
        CHECK_FALSE(lr.ok);
        CAPTURE(lr.error);
        CHECK(has(lr.error, why));
        CHECK(forged.taken == 0);
        CHECK_FALSE(here.kernel.is_loaded("t"));
        CHECK(here.kernel.loaded().empty());
        CHECK_FALSE(here.bus.role_holder("counter").valid());
        forged.release = {};
        forged.running = {};
    };
    forged.release = [](std::string) { return std::string("nothing Loom wrote"); };
    refused("does not pass this Kernel's gate");
    forged.release = [](std::string) { return serialize(ping(1)); };
    refused("does not pass this Kernel's gate");
    forged.release = [](std::string s) { return s.substr(0, s.size() / 2); };
    refused("does not pass this Kernel's gate");
    forged.release = [](std::string s) { return with_field(s, "name", Cell::text("")); };
    refused("names no weave");
    forged.release = [](std::string s) { return with_field(s, "kind", Cell::text("gift")); };
    refused("neither a move nor a copy");
    forged.release = [](std::string s) { return with_field(s, "path", Cell::text(ZEN_SO_WEAVE_B)); };
    refused("its code is elsewhere");
    forged.release = [](std::string s) { return with_field(s, "path", Cell::text("nowhere.so")); };
    refused("open failed");
    forged.release = [](std::string s) {
        const std::string value = serialize(ping(1));
        return with_field(s, "made_with", Cell::bytes(Bytes(value.begin(), value.end())));
    };
    refused("made with no value");
    forged.running = [](ZenRunningWeave* at) { at->instance = nullptr; };
    refused("names no running weave");
    forged.running = [](ZenRunningWeave* at) { at->abi = nullptr; };
    refused("names no running weave");
    static ZenWeaveAbi cut{};
    forged.running = [](ZenRunningWeave* at) {
        cut = *at->abi;
        cut.size = 8;
        at->abi = &cut;
    };
    refused("names no running weave");

    // After all of it the weave is its giver's as it was, and the offer still good.
    CHECK(image.api->count(other.o, "t") == 3);
    const LoadResult lr = here.kernel.adopt(door);
    REQUIRE_MESSAGE(lr.ok, lr.error);
    CHECK(count_of(here.bus, lr.id) == 3);
}

TEST_CASE("what waited for a weave and does not pass the adopter's gate is not delivered, and the "
          "adopter says so") {
    OtherImage image;
    Other other(image);
    other.loads_at_three();
    image.api->ping(other.o, "t", 7);
    Here here(false);
    Forged forged(other.releases(here.kernel.offer_adoption().text()));
    forged.waiting = [](std::string s) { return s.substr(0, s.size() / 2); };
    const LoadResult lr = here.kernel.adopt(&forged.door);
    REQUIRE_MESSAGE(lr.ok, lr.error);
    REQUIRE(here.kernel.taken_in().size() == 1);
    REQUIRE(here.kernel.taken_in()[0].refused.size() == 1);
    CHECK(has(here.kernel.taken_in()[0].refused[0], "could not be read"));
    here.bus.drain_until_idle();
    CHECK(count_of(here.bus, lr.id) == 3);
}

} // TEST_SUITE
