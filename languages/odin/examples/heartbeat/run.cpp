// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The heartbeat's host: a directed Ping to the Odin responder, replying to the Odin collector,
// the tap saying what was delivered; then the responder dies and revives from its own snapshot.
#include "../example_host.hpp"

struct Ping {
    std::int64_t seq;
    ZEN_SHAPE(Ping, 1, ZEN_FIELD(seq));
};

int main(int argc, char** argv) {
    example::Host host(argc, argv);
    const loom::WeaveId responder = host.load("responder", host.library("heartbeat-responder"));
    const loom::WeaveId collector = host.load("collector", host.library("heartbeat-collector"));
    host.bus.add_observer([](const loom::BusEvent& e) {
        const char* kind = e.kind == loom::EventKind::Delivered ? "delivered"
                           : e.kind == loom::EventKind::Refused ? "refused"
                           : e.kind == loom::EventKind::Died     ? "died"
                                                                 : "revived";
        std::cout << "    [tap] " << kind << " " << e.schema_name << "\n" << std::flush;
    });

    std::cout << "directed Ping -> responder (reply_to collector):\n" << std::flush;
    host.bus.send(responder, loom::Message(loom::to_value(Ping{7}), {}, collector));
    host.bus.drain_until_idle();

    std::cout << "responder dies and revives from its own (derived) snapshot:\n" << std::flush;
    const std::string saved = host.bus.snapshot_bytes(responder);
    host.bus.kill(responder);
    const loom::ReviveOutcome ro = host.bus.reload(responder, saved);
    std::cout << "  revived=" << std::boolalpha << ro.revived << "\n";
    return ro.revived ? 0 : 1;
}
