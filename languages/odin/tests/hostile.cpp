// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Forged bytes into an Odin weave's `handle`, `revive` and `create_with`, called straight through
// its descriptor as a host would, with no kernel's gate in front: every truncation and every byte
// flipped of a valid value, noise behind a Zen envelope's magic, and an envelope claiming one
// shape over another's body. Each comes back as a status, and nothing crashes: no exception and
// no Odin panic crosses the seam. Each input goes to the C++ twin too, and draws the same status
// and, for a making, the same words. Run with the folder the weaves were built in.

#include "image.hpp"
#include "weaves/cpp/shapes.hpp"

#include <zen/serialize.hpp>

#include <cstdint>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

namespace {

int failures = 0;
std::size_t probes = 0;

void fail(const std::string& what) {
    ++failures;
    std::cerr << "  FAILED: " << what << "\n";
}

std::string folder;
std::string library(const std::string& name) {
#if defined(_WIN32)
    return folder + "/" + name + ".dll";
#else
    return folder + "/" + name + ".so";
#endif
}

/// Every forgery made from `good`.
std::vector<std::string> forgeries(const std::string& good, const std::string& other) {
    std::vector<std::string> out{std::string()};
    for (std::size_t n = 0; n < good.size(); ++n) {
        out.push_back(good.substr(0, n));
    }
    for (std::size_t at = 0; at < good.size(); ++at) {
        for (const unsigned char mask : {0x01, 0x80, 0xff}) {
            std::string forged = good;
            forged[at] = static_cast<char>(static_cast<unsigned char>(forged[at]) ^ mask);
            out.push_back(forged);
        }
    }
    std::uint32_t x = 88172645u;
    for (int round = 1; round <= 200; ++round) {
        std::string noise = good.substr(0, 2); // the magic, then anything
        for (int i = 0; i < round; ++i) {
            x ^= x << 13, x ^= x >> 17, x ^= x << 5;
            noise.push_back(static_cast<char>(x & 0xff));
        }
        out.push_back(noise);
    }
    // One shape's header over another's body, both ways round.
    const std::size_t cut = std::min(good.size(), other.size()) / 2;
    out.push_back(good.substr(0, cut) + other.substr(cut));
    out.push_back(other.substr(0, cut) + good.substr(cut));
    out.push_back(other);
    return out;
}

bool is_status(ZenStatus st) {
    return st == ZEN_OK || st == ZEN_ERR || st == ZEN_ERR_REFUSED || st == ZEN_ERR_UNKNOWN_SCHEMA;
}

void handle_takes_forged_bytes_as_a_status(const std::string& weave, const std::string& good,
                                           const std::string& other, bool with_setup) {
    witness::Image odin(library(weave + "-odin"));
    witness::Image cpp(library(weave + "-cpp"));
    const std::string setup = loom::serialize(loom::to_value(twin::Setup{5, "five"}));
    void* o = with_setup ? odin.create_with(setup) : odin.create();
    void* c = with_setup ? cpp.create_with(setup) : cpp.create();
    for (const std::string& forged : forgeries(good, other)) {
        ++probes;
        const ZenStatus so = odin.handle(o, forged);
        const ZenStatus sc = cpp.handle(c, forged);
        if (!is_status(so) || so != sc) {
            fail(weave + ": handle answered " + std::to_string(so) + " in Odin and " +
                 std::to_string(sc) + " in C++ to forged bytes of length " +
                 std::to_string(forged.size()));
        }
    }
    odin.destroy(o);
    cpp.destroy(c);
}

void revive_takes_forged_bytes_as_a_status_and_keeps_its_state(const std::string& weave,
                                                               const std::string& other,
                                                               bool with_setup) {
    witness::Image odin(library(weave + "-odin"));
    witness::Image cpp(library(weave + "-cpp"));
    const std::string setup = loom::serialize(loom::to_value(twin::Setup{5, "five"}));
    void* o = with_setup ? odin.create_with(setup) : odin.create();
    void* c = with_setup ? cpp.create_with(setup) : cpp.create();
    const std::string good = odin.snapshot(o);
    for (const std::string& forged : forgeries(good, other)) {
        ++probes;
        const ZenStatus so = odin.revive(o, forged);
        const ZenStatus sc = cpp.revive(c, forged);
        if (!is_status(so) || so != sc) {
            fail(weave + ": revive answered " + std::to_string(so) + " in Odin and " +
                 std::to_string(sc) + " in C++ to forged state of length " +
                 std::to_string(forged.size()));
        }
        if (so != ZEN_OK && odin.snapshot(o) != good) {
            fail(weave + ": a refused revive changed the Odin weave's state");
        }
        if (so == ZEN_OK) {
            // A flip the gate admitted is a state of the shape: put the good one back.
            odin.revive(o, good);
            cpp.revive(c, good);
        }
    }
    odin.destroy(o);
    cpp.destroy(c);
}

void create_with_takes_forged_bytes_as_a_refusal_in_the_same_words() {
    witness::Image odin(library("maker-odin"));
    witness::Image cpp(library("maker-cpp"));
    const std::string good = loom::serialize(loom::to_value(twin::Setup{5, "five"}));
    const std::string other = loom::serialize(loom::to_value(twin::Bump{1}));
    for (const std::string& forged : forgeries(good, other)) {
        ++probes;
        std::string wo, wc;
        void* o = odin.create_with(forged, &wo);
        void* c = cpp.create_with(forged, &wc);
        if ((o == nullptr) != (c == nullptr)) {
            fail("create_with made an instance in one language only, for forged bytes of length " +
                 std::to_string(forged.size()));
        }
        if (o == nullptr && (wo.empty() || wo != wc)) {
            fail("create_with refused in other words: '" + wo + "' and '" + wc + "'");
        }
        if (o != nullptr) {
            odin.destroy(o);
        }
        if (c != nullptr) {
            cpp.destroy(c);
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: hostile <folder of the weave libraries>\n";
        return 2;
    }
    folder = argv[1];
    const std::string ping = loom::serialize(loom::to_value(twin::Ping{12345}));
    const std::string bump = loom::serialize(loom::to_value(twin::Bump{3}));
    const std::string made = loom::serialize(loom::to_value(twin::Made{}));
    const std::string go = loom::serialize(loom::to_value(twin::Go{"role", 1, "as"}));
    handle_takes_forged_bytes_as_a_status("answerer", ping, go, false);
    handle_takes_forged_bytes_as_a_status("maker", bump, ping, true);
    handle_takes_forged_bytes_as_a_status("asker", go, ping, false);
    revive_takes_forged_bytes_as_a_status_and_keeps_its_state("answerer", made, false);
    revive_takes_forged_bytes_as_a_status_and_keeps_its_state("maker", ping, true);
    revive_takes_forged_bytes_as_a_status_and_keeps_its_state("wrongdoer", made, false);
    create_with_takes_forged_bytes_as_a_refusal_in_the_same_words();
    std::cout << probes << " forged inputs, " << failures << " answered otherwise\n";
    return failures == 0 ? 0 : 1;
}
