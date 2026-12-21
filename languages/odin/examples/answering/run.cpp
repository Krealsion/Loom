// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The answering example's host: the Odin chef asks the Odin station, answered at once while the
// station is warm enough, and later, by a deferred answer, once the oven catches up.
#include "../example_host.hpp"

struct Go {
    std::int64_t heat;
    ZEN_SHAPE(Go, 1, ZEN_FIELD(heat));
};
struct OvenHot {
    std::int64_t heat;
    ZEN_SHAPE(OvenHot, 1, ZEN_FIELD(heat));
};

int main(int argc, char** argv) {
    example::Host host(argc, argv);
    const loom::WeaveId station = host.load("station", host.library("answering-station"), {"station"});
    const loom::WeaveId chef = host.load("chef", host.library("answering-chef"));

    std::cout << "immediate (the station is already warm enough for 0):\n" << std::flush;
    host.bus.send(chef, loom::Message(loom::to_value(Go{0})));
    host.bus.drain_until_idle();

    std::cout << "deferred (heat 200 is not there yet; the answer follows the oven):\n" << std::flush;
    host.bus.send(chef, loom::Message(loom::to_value(Go{200})));
    host.bus.drain_until_idle();
    host.bus.send(station, loom::Message(loom::to_value(OvenHot{250})));
    host.bus.drain_until_idle();
    return 0;
}
