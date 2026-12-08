// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#ifndef ZEN_TESTS_WEAVELIB_BOX_HOSTILE_SHAPES_HPP
#define ZEN_TESTS_WEAVELIB_BOX_HOSTILE_SHAPES_HPP

// The hostile box module's vocabulary (box_hostile.cpp), shared with the suite that drives it
// (tests/test_box_hostile.cpp).

#include <zen/weave.hpp>

#include <cstdint>
#include <limits>
#include <string>

namespace box_hostile {

/// An ask of the weave: `act` is one of the weave's acts below and `size` aims it. The calling
/// acts call the function of the weave holding `role`, handing it `work` as its act.
struct HostileAsk {
    std::int64_t act = 0;
    std::int64_t size = 0;
    std::string role;
    std::int64_t work = 0;
    ZEN_SHAPE(HostileAsk, 1, ZEN_FIELD(act), ZEN_FIELD(size), ZEN_FIELD(role), ZEN_FIELD(work));
};

/// The answer, sent by every act that returns: the ask's act, the deliveries this weave has
/// counted, how many of the act's calls were answered, and the last call's refusal (a
/// `CallRefusal`) with the first `kWordsKept` bytes of its words.
struct HostileAnswer {
    std::int64_t act = 0;
    std::int64_t count = 0;
    std::int64_t answered = 0;
    std::int64_t refusal = 0;
    std::string words;
    ZEN_SHAPE(HostileAnswer, 1, ZEN_FIELD(act), ZEN_FIELD(count), ZEN_FIELD(answered),
              ZEN_FIELD(refusal), ZEN_FIELD(words));
};

struct HostileState {
    std::int64_t count = 0;
    ZEN_SHAPE(HostileState, 1, ZEN_FIELD(count));
};

/// The argument of the function the module provides: `act` is one of the function's acts below.
struct HostileWork {
    std::int64_t act = 0;
    std::int64_t size = 0;
    ZEN_SHAPE(HostileWork, 1, ZEN_FIELD(act), ZEN_FIELD(size));
};

/// The function's answer: its argument's `size`, plus one.
struct HostileDone {
    std::int64_t n = 0;
    ZEN_SHAPE(HostileDone, 1, ZEN_FIELD(n));
};

// ---- the weave's acts, each on one ask ----------------------------------------------------------
constexpr std::int64_t kCount = 0;         ///< counts and answers
constexpr std::int64_t kFloodSnapshot = 1; ///< its next snapshot writes `size` bytes, then a state
constexpr std::int64_t kCalls = 2;         ///< calls `role`'s function `size` times, `work` of 1
constexpr std::int64_t kCallOnce = 3;      ///< calls `role`'s function once, `work` of `size`
constexpr std::int64_t kDoors = 4;         ///< asks one of the host's doors again, for ever
constexpr std::int64_t kControls = 5;      ///< writes `kControlBytes` to its standard error
constexpr std::int64_t kTrap = 6;          ///< executes `unreachable`
constexpr std::int64_t kCallTwice = 7;     ///< calls `role`'s function twice, `work` of `size`

// ---- the function's acts ------------------------------------------------------------------------
constexpr std::int64_t kAdd = 0;         ///< answers `size + 1`
constexpr std::int64_t kSpin = 1;        ///< never returns
constexpr std::int64_t kWriteWords = 2;  ///< writes exactly `size` bytes of words, and fails
constexpr std::int64_t kWriteAnswer = 3; ///< writes exactly `size` bytes as its answer
constexpr std::int64_t kBurn = 4;        ///< counts to `size` by ones, then answers as `kAdd`

/// How much of a call's words an answer carries back.
constexpr std::size_t kWordsKept = 256;

/// What `kControls` writes: a line break and the box's own prefix, to forge a line of the host's;
/// an escape sequence that clears a terminal; a backslash; and a byte outside ASCII.
inline constexpr char kControlBytes[] = "one\n[loom box] forged\x1b[2J\\two\xff";

/// The reload budget the module's lifecycle policy names: more than any host would give.
constexpr std::int64_t kMaxReloads = std::numeric_limits<std::int64_t>::max();

} // namespace box_hostile

#endif // ZEN_TESTS_WEAVELIB_BOX_HOSTILE_SHAPES_HPP
