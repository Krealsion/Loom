// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The weave a project builds beside Loom's source, in a named namespace, so its shapes'
// schema_of<T>() statics are the vague-linkage kind the weave build contract exists for (KERN-05).
// Linking it with Loom's libraries is what the subdirectory witness builds: on the MSVC ABI every
// object of the image must name one C++ runtime.

#include <zen/kernel/export.hpp>
#include <zen/weave.hpp>

#include <cstdint>

namespace subdirectory_witness {

struct Ping {
    std::int64_t seq;
    ZEN_SHAPE(Ping, 1, ZEN_FIELD(seq));
};

struct Seen {
    std::int64_t count;
    ZEN_SHAPE(Seen, 1, ZEN_FIELD(count));
};

class Counter final : public loom::WeaveBase<Counter, Seen, loom::Accept<Ping>> {
public:
    void on(const Ping&, loom::Mail&) { ++state_.count; }
};

} // namespace subdirectory_witness

ZEN_EXPORT_WEAVE(subdirectory_witness::Counter)
