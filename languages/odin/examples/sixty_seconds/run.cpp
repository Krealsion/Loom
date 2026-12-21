// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The host the sixty seconds runs in: Loom's kernel loads the two Odin weaves from their
// libraries, and the host sends one Ping to the responder with the listener as its reply
// address, as Loom's README does with two C++ weaves. The shapes here are the C++ twins of the
// Odin ones: one shape, one content id, so the bus admits the host's Ping at the Odin door.
#include "../example_host.hpp"

struct Ping {
    std::int64_t seq;
    ZEN_SHAPE(Ping, 1, ZEN_FIELD(seq));
};
struct Count {
    std::int64_t handled;
    ZEN_SHAPE(Count, 1, ZEN_FIELD(handled));
};

int main(int argc, char** argv) {
    example::Host host(argc, argv);
    const loom::WeaveId responder = host.load("responder", host.library("responder"));
    const loom::WeaveId listener = host.load("listener", host.library("listener"));
    host.bus.send(responder, loom::Message(loom::to_value(Ping{7}), {}, listener));
    host.bus.drain_until_idle();
    const Count r = host.state<Count>(responder);
    const Count l = host.state<Count>(listener);
    std::cout << "responder handled " << r.handled << ", listener handled " << l.handled << "\n";
    return r.handled == 1 && l.handled == 1 ? 0 : 1;
}
