// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The second copy of Loom the suite `between_looms` meets (other_loom.h). It is its own image with
// its own Loom inside, the kernel's sources among them, and is opened by the test like any library.

#include "other_loom.h"

#include "../switchboard_fixtures.hpp"

#include <zen/gate.hpp>
#include <zen/kernel/adopted.hpp>
#include <zen/kernel/kernel.hpp>
#include <zen/serialize.hpp>
#include <zen/weave.hpp>
#include <zen/weave/ask_ended.hpp>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace loom;
using namespace sbfx;

struct OtherLoom {
    Switchboard bus;
    Kernel kernel;
    Released released;
    std::vector<std::int64_t> pings;
    std::string adopted;
    Registered hearer;
    Registered asker;
    std::vector<std::string> answers;

    explicit OtherLoom(int speaks) : kernel(bus, policy(speaks)) {
        bus.add_observer([this](const BusEvent& e) {
            if (e.kind == EventKind::Delivered && e.schema_name == "Ping" && e.payload != nullptr) {
                pings.push_back(e.payload->get("seq")->as_int());
            }
        });
        hearer = register_probe(bus, {schema_of<Adopted>()});
        hearer.weave->on_handle = [this](const Message& in, Bus&, ProbeWeave&) {
            const Adopted a = from_value<Adopted>(in.payload);
            adopted = a.name;
            for (const std::string& role : a.roles) {
                adopted += " " + role;
            }
            adopted += " " + a.giver + " " + a.kind;
        };
        asker = register_probe(bus, {pong_schema(), schema_of<AskEnded>()});
        asker.weave->on_handle = [this](const Message& in, Bus&, ProbeWeave&) {
            const std::string name = in.payload.schema().name();
            answers.push_back(name == AskEnded::zen_name ? "AskEnded" : name);
        };
    }

    static AdmissionPolicy policy(int speaks) {
        if (speaks == 2) {
            return [](const AdmissionRequest&) {
                return AdmissionVerdict::refuse("the other host admits nothing");
            };
        }
        if (speaks == 3) {
            return [](const AdmissionRequest& asked) {
                return asked.stage == AdmissionStage::Speak
                           ? AdmissionVerdict::refuse("the other host lets it say nothing it says")
                           : AdmissionVerdict::admit(Grant{}, "the other host opens it");
            };
        }
        if (speaks == 0) {
            return [](const AdmissionRequest&) {
                return AdmissionVerdict::admit(Grant{}, "the other host lets it say nothing");
            };
        }
        return fixture_admission();
    }
};

namespace {

void say(OtherWords* out, const std::string& words) {
    if (out != nullptr) {
        std::snprintf(out->text, sizeof out->text, "%s", words.c_str());
    }
}

const OtherLoomApi api = {
    [](OtherWords* out) { say(out, std::string(Kernel::loom_mark())); },
    [](int speaks) { return new OtherLoom(speaks); },
    [](OtherLoom* o) { delete o; },
    [](OtherLoom* o, const char* name, const char* path, const char* role, OtherWords* why) {
        const LoadResult r = o->kernel.load(name, path, std::string(role));
        say(why, r.error);
        return r.ok ? 1 : 0;
    },
    [](OtherLoom* o, const char* name) { return o->kernel.unload(name) ? 1 : 0; },
    [](OtherLoom* o, const char* name, const char* path) {
        return o->kernel.reload_from(name, path).reloaded ? 1 : 0;
    },
    [](OtherLoom* o, const char* name) { return o->kernel.is_loaded(name) ? 1 : 0; },
    [](OtherLoom* o, const char* role) {
        return o->bus
                       .register_weave(std::make_unique<ProbeWeave>(
                                           std::vector<std::shared_ptr<const Schema>>{ping_schema()}),
                                       Grant{}, std::string(role))
                       .valid()
                   ? 1
                   : 0;
    },
    [](OtherLoom* o, OtherWords* text) { say(text, o->kernel.offer_adoption().text()); },
    [](OtherLoom* o, const char* offer) {
        return o->kernel.withdraw_offer(AdoptionOffer::from_text(offer)) ? 1 : 0;
    },
    [](OtherLoom* o, const ZenHandOver* door, OtherWords* why) {
        const LoadResult r = o->kernel.adopt(door);
        say(why, r.error);
        return r.ok ? 1 : 0;
    },
    [](OtherLoom* o, const char* name, const char* offer, int copy,
       OtherWords* why) -> const ZenHandOver* {
        std::string words;
        const AdoptionOffer to = AdoptionOffer::from_text(offer);
        o->released = Released{};
        const bool made = copy != 0 ? o->kernel.copy(name, to, &o->released, &words)
                                    : o->kernel.release(name, to, &o->released, &words);
        say(why, words);
        return made ? o->released.between_looms() : nullptr;
    },
    [](OtherLoom* o) { o->released = Released{}; },
    [](OtherLoom* o, const char* name, std::int64_t seq) {
        o->bus.send(o->kernel.weave_id(name), Message(ping(seq)));
    },
    [](OtherLoom* o) { o->bus.drain_until_idle(); },
    [](OtherLoom* o, OtherWords* out) {
        std::string all;
        for (const std::int64_t seq : o->pings) {
            all += (all.empty() ? "" : " ") + std::to_string(seq);
        }
        say(out, all);
    },
    [](OtherLoom* o, const char* name) -> std::int64_t {
        const WeaveId id = o->kernel.weave_id(name);
        if (!id.valid()) {
            return -1;
        }
        Admission a = admit(parse(o->bus.snapshot_bytes(id)), counter_schema());
        return a.ok() ? a.value().get("count")->as_int() : -1;
    },
    [](OtherLoom* o, const char* name, ZenByteSink out) {
        const WeaveId id = o->kernel.weave_id(name);
        if (!id.valid()) {
            return 0;
        }
        const std::string bytes = o->bus.snapshot_bytes(id);
        out.write(out.ctx, reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
        return 1;
    },
    [](OtherLoom* o, const char* name, const std::uint8_t* value, std::size_t len) {
        const Unverified u =
            parse(std::string_view(reinterpret_cast<const char*>(value), len));
        const auto door = o->bus.resolve_schema(u.claimed_name(), u.claimed_version());
        if (!door) {
            return 0;
        }
        Admission a = admit(u, door);
        return a.ok() && o->bus.send(o->kernel.weave_id(name), Message(std::move(a).value())).valid()
                   ? 1
                   : 0;
    },
    [](OtherLoom* o, OtherWords* out) { say(out, o->adopted); },
    [](OtherLoom* o, OtherWords* out) {
        std::string all;
        if (!o->kernel.taken_in().empty()) {
            for (const std::string& each : o->kernel.taken_in().back().refused) {
                all += each + "\n";
            }
        }
        say(out, all);
    },
    [](OtherLoom* o, OtherWords* out) {
        if (o->kernel.given_away().empty()) {
            return say(out, "");
        }
        const GivenAway& g = o->kernel.given_away().back();
        say(out, g.name + " " + name_of(g.kind) + " " + std::to_string(g.to) + " " + g.loom + " " +
                     std::to_string(g.seqs.size()));
    },
    [](OtherLoom* o, void (*then)(void*), void* ctx) {
        Registered inside = register_probe(o->bus, {tick_schema()});
        inside.weave->on_handle = [then, ctx](const Message&, Bus&, ProbeWeave&) { then(ctx); };
        o->bus.send(inside.id, Message(tick(1)));
        o->bus.drain_until_idle();
        o->bus.unregister_weave(inside.id);
    },
    [](OtherLoom* o, const char* name, std::int64_t seq) {
        (void)o->bus.ask_as(o->asker.id, {}, o->kernel.weave_id(name), {}, Message(ping(seq)));
    },
    [](OtherLoom* o, OtherWords* out) {
        std::string all;
        for (const std::string& each : o->answers) {
            all += (all.empty() ? "" : " ") + each;
        }
        say(out, all);
    },
    []() { return static_cast<std::int64_t>(kernel_lifetime_counts().instances_created); },
    []() { return static_cast<std::int64_t>(kernel_lifetime_counts().instances_destroyed); },
    []() { return let_go_of_modules() ? 1 : 0; },
};

} // namespace

extern "C" ZEN_KERNEL_EXPORT const OtherLoomApi* zen_test_other_loom() { return &api; }
