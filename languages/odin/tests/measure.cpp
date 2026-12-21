// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// What a message costs through an Odin weave beside the same weave in C++, loaded the same way:
// one host loads answerer-odin and answerer-cpp, and for each sends a Ping and drains the bus, a
// round many times over, the answer and the publication each weave makes included. Rounds are
// timed in batches, each weave's batches taking turns, and the median batch is reported, in
// nanoseconds a message. Not a test: run with the folder the weaves were built in, and the number
// of rounds.

#include "../examples/example_host.hpp"
#include "weaves/cpp/shapes.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    example::Host host(argc, argv);
    const std::int64_t rounds = argc > 2 ? std::atoll(argv[2]) : 200000;
    constexpr std::int64_t kBatch = 1000;
    const loom::WeaveId odin = host.load("answerer-odin", host.library("answerer-odin"));
    const loom::WeaveId cpp = host.load("answerer-cpp", host.library("answerer-cpp"));
    const loom::Value ping = loom::to_value(twin::Ping{1});
    std::vector<double> per_odin, per_cpp;
    const auto batch = [&](loom::WeaveId target) {
        const auto start = std::chrono::steady_clock::now();
        for (std::int64_t i = 0; i < kBatch; ++i) {
            host.bus.send(target, loom::Message(ping));
            host.bus.drain_until_idle();
        }
        const auto ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start);
        return ns.count() / static_cast<double>(kBatch);
    };
    for (int warm = 0; warm < 5; ++warm) {
        batch(odin);
        batch(cpp);
    }
    for (std::int64_t done = 0; done < rounds; done += kBatch) {
        per_odin.push_back(batch(odin));
        per_cpp.push_back(batch(cpp));
    }
    const auto median = [](std::vector<double> v) {
        std::sort(v.begin(), v.end());
        return v[v.size() / 2];
    };
    const twin::Count o = host.state<twin::Count>(odin);
    const twin::Count c = host.state<twin::Count>(cpp);
    std::cout << "rounds a weave: " << rounds << " (batches of " << kBatch << ")\n"
              << "odin  ns/message (median batch): " << median(per_odin) << "\n"
              << "c++   ns/message (median batch): " << median(per_cpp) << "\n"
              << "handled: odin " << o.handled << ", c++ " << c.handled << "\n";
    return o.handled == c.handled ? 0 : 1;
}
