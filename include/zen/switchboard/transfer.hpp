// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss
#ifndef ZEN_SWITCHBOARD_TRANSFER_HPP
#define ZEN_SWITCHBOARD_TRANSFER_HPP

// The bus's half of a weave going to another bus in this process, whole (a move) or as a copy:
// the envelopes waiting for it, taken off the bus it leaves in their order or copied, and what a
// move ends there, the asks of others it was to answer and its own asks that nothing there can
// answer now. Who may take a weave, and when, is its host's to decide (the Kernel's
// `adopt`, docs/reference/kernel.md#handing-a-weave-to-another-kernel); this unit does what that
// decision leaves to the bus. A unit the bus consults, so the Switchboard's own file and class do
// not take the subject on.

#include <zen/switchboard/asks.hpp>
#include <zen/switchboard/bus.hpp>
#include <zen/switchboard/message.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace loom {

class Switchboard;

/// The shape a host publishes when a weave arrives on its bus (`loom::Adopted`,
/// zen/kernel/adopted.hpp). Only a host says it: from any weave, whatever its grant, the bus
/// refuses it `CapabilityDenied`, and the same nested in another shape's open field.
inline constexpr const char* kAdoptedShape = "loom.kernel.Adopted";

/// Whether `shape` is one only a host speaks and never a weave: `kAdoptedShape`, and no other.
bool host_only_shape(std::string_view shape) noexcept;

/// What a weave takes with it to another bus, or what a copy of it is given there: the envelopes
/// that were waiting for it on the bus it leaves, in their order, and, for a move, its own asks
/// that ended because it left.
struct WaitingEnvelopes {
    struct One {
        /// As the other bus delivers it: from no sender and with no reply address, since the ids
        /// of the bus it waited on name nothing there, and so with no right to an answer.
        Message msg;
        /// The role it was addressed to, which the weave holds there too; empty when it was
        /// addressed to the weave itself or was its copy of a publication.
        std::string role;
        /// Loom's notice to the weave about its own conversation (`DispatchRefusal` or
        /// `AskEnded`), attested again where it arrives; `None` for every other envelope.
        Provenance::Kind notice = Provenance::Kind::None;
    };
    std::vector<One> envelopes;
    std::vector<std::uint64_t> seqs; ///< each one's seq on the bus it waited on, in order
    std::vector<AskFacts> ended;     ///< the weave's own asks that ended because it left
};

/// The doors a host uses to hand a weave's waiting envelopes from one bus to another. Each is
/// called between turns, never while either bus is dispatching (`dispatching`), with the weave
/// registered on the bus it is read from.
struct WeaveTransfer {
    /// Whether `bus` is inside a dispatch turn: a handler, or an observer told of a delivery,
    /// is running. Nothing may leave a bus then, as nothing may be removed from under its own
    /// callback (LIFE-06).
    static bool dispatching(const Switchboard& bus) noexcept;

    /// Whether an envelope of this shape can be read where the weave goes; empty: every one can.
    using Readable = std::function<bool(const Schema&)>;

    /// Take off `from` every envelope waiting for `id`, which leaves it next: each addressed to
    /// it or to a role it holds, its copy of each publication, and Loom's notices to it. Each one
    /// is decided on `from` as refused `NoSuchTarget`, in the words "moved to `where`", in the
    /// journal and on the tap, and counts toward no fence and no sender's bound from then on.
    ///
    /// One its author could not send now stays where it is, to be refused at its turn as it
    /// would have been: the author's life ended or it is sealed, or its authority does not permit
    /// it (`speech_permitted`, the question delivery asks). An ask among those taken ends for
    /// its asker on `from`, `RespondentRemoved`. An answer for `id` goes no further, and the ask
    /// it answers is among `ended`; so is each ask of `id`'s still queued on `from`, and each one
    /// a respondent on `from` keeps an answer for, whose spend is then refused in the same words.
    ///
    /// With `readable`, an ordinary one whose shape it answers false for stays too, as one that
    /// could not be read where the weave goes; its turn here then finds the weave gone.
    static WaitingEnvelopes take_waiting(Switchboard& from, WeaveId id, const std::string& where,
                                         const Readable& readable = {});

    /// The ordinary envelopes `take_waiting` would take, each left where it is, for a copy of
    /// `id`: no notice and no answer, which are about `id`'s own conversations. An ask among them
    /// reaches the copy as a plain send, so only the weave it was sent to can answer it.
    static WaitingEnvelopes copy_waiting(const Switchboard& from, WeaveId id,
                                         const Readable& readable = {});

    /// Queue on `to`, for `id`, the envelopes in `waiting`, behind whatever `to` already holds
    /// and in their order: each as the host's send to `id` or to its role, gated there at its
    /// delivery against what `id` accepts, and each notice as Loom's own to `id` as it is now.
    /// Then tell `id` that each ask in `ended` ended, `RespondentRemoved`.
    static void deliver_waiting(Switchboard& to, WeaveId id, WaitingEnvelopes waiting);
};

} // namespace loom

#endif // ZEN_SWITCHBOARD_TRANSFER_HPP
