// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The hostile box module: a module written by hand to cost its host what a box bounds, built only
// as a WebAssembly module for the `box` suite (tests/test_box_hostile.cpp). A weave built with
// Loom's own tools writes each value to a host sink once and stops, so no honest weave reaches
// these bounds: this module's descriptor is its own, and its slots write to the host's sinks as
// untrusted code may, as many bytes as an ask names. Its weave is ordinary and answers; each
// hostile act runs on one ask (box_hostile_shapes.hpp). BOX_HOSTILE_FLOODS_ITS_MAKING builds the
// variant whose making writes past the bound and refuses.

#include "box_hostile_shapes.hpp"

#include <zen/kernel/export.hpp>
#include <zen/weave.hpp>

#include <cstdint>
#include <cstdio>
#include <string_view>

using namespace loom;
using namespace box_hostile;

namespace {

/// The host's answer door, as the module glue imports it. `kDoors` asks it with bytes no gate
/// admits, so each ask is the host's work, costs this module one step, and leaves nothing queued.
extern "C" __attribute__((import_module("zen_host"), import_name("answer"))) std::int32_t
hostile_answer_door(const std::uint8_t* payload, std::size_t len);

/// The bytes the next snapshot writes before the weave's state: set by one delivery, written in
/// the snapshot the box takes once that delivery has completed.
std::int64_t g_snapshot_flood = 0;

/// `bytes` bytes into `sink`, a piece at a time: each write names a span inside this module's
/// memory, so only their sum can pass what the host will hold.
void flood(ZenByteSink sink, std::int64_t bytes) {
    static std::uint8_t piece[std::size_t{1} << 20];
    while (bytes > 0) {
        const std::size_t n = bytes < static_cast<std::int64_t>(sizeof(piece))
                                  ? static_cast<std::size_t>(bytes)
                                  : sizeof(piece);
        sink.write(sink.ctx, piece, n);
        bytes -= static_cast<std::int64_t>(n);
    }
}

class BoxHostile final : public WeaveBase<BoxHostile, HostileState, Accept<HostileAsk>,
                                          Emit<HostileAnswer>, Claims<>, Provides<HostileWork>> {
public:
    LifecyclePolicy policy_config() const { return LifecyclePolicy{kMaxReloads, true}; }

    void on(const HostileAsk& ask, Mail& mail) {
        ++state_.count;
        HostileAnswer answer{ask.act, state_.count, 0, 0, ""};
        if (ask.act == kFloodSnapshot) {
            g_snapshot_flood = ask.size;
        }
        if (ask.act == kCalls || ask.act == kCallOnce || ask.act == kCallTwice) {
            const std::int64_t times =
                ask.act == kCalls ? ask.size : ask.act == kCallTwice ? 2 : 1;
            const HostileWork work{ask.work, ask.act == kCalls ? 1 : ask.size};
            for (std::int64_t i = 0; i < times; ++i) {
                const Called<HostileDone> got = mail.call<HostileDone>(ask.role, work);
                answer.answered += got ? 1 : 0;
                answer.refusal = static_cast<std::int64_t>(got.refusal());
                answer.words = got.words().substr(0, kWordsKept);
            }
        }
        if (ask.act == kDoors) {
            static const std::uint8_t kNoValue[] = {'n', 'o'};
            for (;;) {
                (void)hostile_answer_door(kNoValue, sizeof(kNoValue));
            }
        }
        if (ask.act == kControls) {
            (void)std::fwrite(kControlBytes, 1, sizeof(kControlBytes) - 1, stderr);
        }
        if (ask.act == kTrap) {
            __builtin_trap();
        }
        (void)mail.answer(answer);
    }

    static HostileDone provide(const HostileWork& work) {
        if (work.act == kSpin) {
            for (volatile std::int64_t spun = 0;;) {
                spun = spun + 1;
            }
        }
        if (work.act == kBurn) {
            for (volatile std::int64_t counted = 0; counted < work.size;) {
                counted = counted + 1;
            }
        }
        return HostileDone{work.size + 1};
    }
};

} // namespace

// The weave's own descriptor, under another name: this module's `zen_weave_abi` is the one
// written by hand below, which wraps it.
#define zen_weave_abi box_hostile_woven_abi
ZEN_EXPORT_WEAVE(BoxHostile)
#undef zen_weave_abi

namespace {

void* hostile_create(ZenByteSink refusal) {
#if defined(BOX_HOSTILE_FLOODS_ITS_MAKING)
    // One byte more than a box that no grant has mounted may hold.
    flood(refusal, (std::int64_t{64} << 20) + 1);
    return nullptr;
#else
    return box_hostile_woven_abi()->create(refusal);
#endif
}

ZenStatus hostile_snapshot(void* instance, ZenByteSink sink) {
    const std::int64_t bytes = g_snapshot_flood;
    g_snapshot_flood = 0;
    flood(sink, bytes);
    return box_hostile_woven_abi()->snapshot(instance, sink);
}

/// The function's two writing acts, done here so that exactly the bytes asked for are written;
/// every other act is the weave's own `provide`.
ZenStatus hostile_provide(const std::uint8_t* argument, std::size_t len, ZenByteSink answer,
                          ZenByteSink words) {
    Admission admitted =
        admit(parse(std::string_view(reinterpret_cast<const char*>(argument), len)),
              schema_of<HostileWork>());
    if (admitted.ok()) {
        const HostileWork work = from_value<HostileWork>(admitted.value());
        if (work.act == kWriteWords) {
            flood(words, work.size);
            return ZEN_ERR;
        }
        if (work.act == kWriteAnswer) {
            flood(answer, work.size);
            return ZEN_OK;
        }
    }
    return box_hostile_woven_abi()->provide(argument, len, answer, words);
}

} // namespace

extern "C" ZEN_KERNEL_EXPORT const ZenWeaveAbi* zen_weave_abi(void) {
    static const ZenWeaveAbi abi = [] {
        ZenWeaveAbi by_hand = *box_hostile_woven_abi();
        by_hand.create = &hostile_create;
        by_hand.snapshot = &hostile_snapshot;
        by_hand.provide = &hostile_provide;
        return by_hand;
    }();
    return &abi;
}
