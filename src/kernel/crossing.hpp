// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#ifndef ZEN_KERNEL_CROSSING_HPP
#define ZEN_KERNEL_CROSSING_HPP

// Internal to the kernel: the shapes that cross a ZenHandOver (zen/kernel/hand_over.h) as value
// bytes, and the two ways they are read and written. The two sides may be two versions of Loom, so
// a shape here that changes takes the next version, as any shape on a bus does, and the side that
// reads admits it against its own definition.

#include <zen/gate.hpp>
#include <zen/serialize.hpp>
#include <zen/weave/shape.hpp>

#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

namespace loom::detail {

/// What a release says of itself: who gives, what runs and where from, and for a copy its state.
struct HandOverRelease {
    std::string name;  ///< its name on the giver
    std::string kind;  ///< "move" or "copy"
    std::string path;  ///< the image it runs
    std::vector<std::string> roles;
    std::string giver; ///< the giver's identity in its copy of Loom, canonical unsigned decimal
    std::string loom;  ///< that copy's mark
    loom::Bytes made_with; ///< the value it was made with, in its canonical bytes, or none
    loom::Bytes state;     ///< a copy's: the original's snapshot
    bool boxed = false;    ///< a move's: it runs in a box, which goes by the door's `box`

    using ZenSelf = HandOverRelease;
    static constexpr const char* zen_name = "loom.kernel.HandOverRelease";
    static constexpr std::uint32_t zen_version = 1;
    template <int ZenLazy = 0>
    static auto zen_fields() {
        return std::make_tuple(ZEN_FIELD(name), ZEN_FIELD(kind), ZEN_FIELD(path), ZEN_FIELD(roles),
                               ZEN_FIELD(giver), ZEN_FIELD(loom), ZEN_FIELD(made_with),
                               ZEN_FIELD(state), ZEN_FIELD(boxed));
    }
};

/// What the giver keeps beside a box's memory (`BoxCarried`), which itself crosses as it is.
struct HandOverBox {
    std::string digest;
    std::int64_t weave = 0;
    std::int64_t reloads = 0;
    bool have_good = false;
    loom::Bytes last_good;
    bool made = false;
    loom::Bytes made_with;

    using ZenSelf = HandOverBox;
    static constexpr const char* zen_name = "loom.kernel.HandOverBox";
    static constexpr std::uint32_t zen_version = 1;
    template <int ZenLazy = 0>
    static auto zen_fields() {
        return std::make_tuple(ZEN_FIELD(digest), ZEN_FIELD(weave), ZEN_FIELD(reloads),
                               ZEN_FIELD(have_good), ZEN_FIELD(last_good), ZEN_FIELD(made),
                               ZEN_FIELD(made_with));
    }
};

/// One envelope that waited for the weave (`WaitingEnvelopes::One`). A correlation crosses as the
/// 64 bits it is, which an Int holds signed.
struct HandOverEnvelope {
    std::string role;
    std::int64_t notice = 0; ///< Provenance::Kind: a notice of Loom's to the weave, or none
    std::int64_t correlation = 0;
    loom::Bytes payload;

    using ZenSelf = HandOverEnvelope;
    static constexpr const char* zen_name = "loom.kernel.HandOverEnvelope";
    static constexpr std::uint32_t zen_version = 1;
    template <int ZenLazy = 0>
    static auto zen_fields() {
        return std::make_tuple(ZEN_FIELD(role), ZEN_FIELD(notice), ZEN_FIELD(correlation),
                               ZEN_FIELD(payload));
    }
};

/// One ask of the weave's own that ended because it left (`AskFacts`), as it is told of it. Its
/// attempt, target and correlation are the giver's, as the weave knows them, and cross as bits.
struct HandOverAsk {
    std::int64_t attempt = 0;
    std::int64_t target = 0;
    std::string role;
    std::string shape;
    std::int64_t version = 0;
    std::int64_t correlation = 0;

    using ZenSelf = HandOverAsk;
    static constexpr const char* zen_name = "loom.kernel.HandOverAsk";
    static constexpr std::uint32_t zen_version = 1;
    template <int ZenLazy = 0>
    static auto zen_fields() {
        return std::make_tuple(ZEN_FIELD(attempt), ZEN_FIELD(target), ZEN_FIELD(role),
                               ZEN_FIELD(shape), ZEN_FIELD(version), ZEN_FIELD(correlation));
    }
};

/// What comes with it once it is taken.
struct HandOverWaiting {
    std::vector<HandOverEnvelope> envelopes; ///< in their order
    std::vector<HandOverAsk> ended;

    using ZenSelf = HandOverWaiting;
    static constexpr const char* zen_name = "loom.kernel.HandOverWaiting";
    static constexpr std::uint32_t zen_version = 1;
    template <int ZenLazy = 0>
    static auto zen_fields() {
        return std::make_tuple(ZEN_FIELD(envelopes), ZEN_FIELD(ended));
    }
};

template <class T>
std::string bytes_of(const T& said) {
    return serialize(to_value(said));
}

inline loom::Bytes as_field(const std::string& bytes) {
    return loom::Bytes(bytes.begin(), bytes.end());
}
inline std::string from_field(const loom::Bytes& bytes) {
    return std::string(bytes.begin(), bytes.end());
}

/// What the other side said, admitted against this side's own definition of it; false with the
/// gate's words.
template <class T>
bool read(const std::string& bytes, T& out, std::string& why) {
    const Admission said = admit(parse(bytes), schema_of<T>());
    if (!said.ok()) {
        why = said.first_error().message();
        return false;
    }
    out = from_value<T>(said.value());
    return true;
}

} // namespace loom::detail

#endif // ZEN_KERNEL_CROSSING_HPP
