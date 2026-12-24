// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The bus's half of a weave going to another bus: zen/switchboard/transfer.hpp says what it does.

#include "../detail/speech.hpp"

#include <zen/switchboard/switchboard.hpp>
#include <zen/switchboard/transfer.hpp>

#include <algorithm>
#include <deque>
#include <utility>

namespace loom {

bool host_only_shape(std::string_view shape) noexcept { return shape == kAdoptedShape; }

bool WeaveTransfer::dispatching(const Switchboard& bus) noexcept { return bus.in_dispatch_; }

namespace {

/// What one envelope waiting for the weave is to the weave's going.
enum class Waiting : std::uint8_t {
    No,       ///< it waits for someone else, or is an admission, which no weave going concerns
    Ordinary, ///< ordinary speech or a host's send, which goes with the weave if its author may
    Notice,   ///< Loom's notice to the weave about its own conversation
    Answer,   ///< an answer to the weave's own ask, which nothing on the other bus asked for
};

} // namespace

WaitingEnvelopes WeaveTransfer::take_waiting(Switchboard& from, WeaveId id,
                                             const std::string& where, const Readable& readable) {
    WaitingEnvelopes out;
    const Switchboard::WeaveRecord* weave = from.find(id);
    if (weave == nullptr) {
        return out;
    }
    const std::vector<std::string> roles = weave->roles;
    const std::uint64_t life = weave->life;
    const std::uint64_t incarnation = weave->incarnation;
    const auto kind_of = [&](const Switchboard::Envelope& env) {
        const bool for_it = env.role.empty()
                                ? env.target == id
                                : std::find(roles.begin(), roles.end(), env.role) != roles.end();
        if (!for_it || env.admission.present) {
            return Waiting::No;
        }
        if (env.msg.provenance.dispatch_refused() || env.msg.provenance.ask_ended()) {
            // A notice for an earlier life or code of the weave would be dropped at its turn, so
            // it stays to be dropped there; one for the weave as it is goes with it.
            return env.sender_life == life && env.refusal_incarnation == incarnation
                       ? Waiting::Notice
                       : Waiting::No;
        }
        if (env.answer_target.present) {
            return Waiting::Answer;
        }
        return Waiting::Ordinary;
    };
    // The author is asked now, as delivery would ask it, because no later delivery can: on the
    // other bus the envelope is the host's send, and its author is not there to be asked.
    const auto may_go = [&from, &readable](const Switchboard::Envelope& env) {
        if (readable && !readable(env.msg.payload.schema())) {
            return false;
        }
        if (!env.gated) {
            return true;
        }
        const Switchboard::WeaveRecord* author = from.find(env.msg.sender);
        return env.msg.sender.valid() && author != nullptr && author->alive &&
               author->life == env.sender_life && !author->sealed_by.valid() &&
               detail::speech_permitted(author->grant.live(), author->delegated, env.msg.payload,
                                        env.target, env.role);
    };

    std::deque<Switchboard::Envelope> stays;
    std::vector<std::pair<Switchboard::Envelope, Waiting>> taken;
    for (Switchboard::Envelope& env : from.queue_) {
        if (env.gated && env.msg.sender == id && env.ask.present()) {
            // Its own ask, still queued: it stays, to be refused at its turn as speech of a life
            // that left this bus (MSG-03), which tells no asker; the weave is told here instead.
            out.ended.push_back(env.ask);
        }
        const Waiting kind = kind_of(env);
        if (kind == Waiting::No || (kind == Waiting::Ordinary && !may_go(env))) {
            stays.push_back(std::move(env));
        } else {
            taken.emplace_back(std::move(env), kind);
        }
    }
    from.queue_.swap(stays);

    std::vector<AskFacts> asks_ended;
    std::vector<BusEvent> told;
    for (auto& [env, kind] : taken) {
        if (env.sender_accounted) {
            from.pending_.give_back(env.msg.sender, env.weight);
        }
        from.fence_dispatched(env.fence);
        Refusal moved{RefusalReason::NoSuchTarget, {}};
        moved.error.detail =
            (kind == Waiting::Answer ? "the asker moved to " : "moved to ") + where;
        from.record(env.seq, Disposition::Refused, moved);
        BusEvent ev;
        ev.kind = EventKind::Refused;
        ev.seq = env.seq;
        ev.target = env.target;
        ev.sender = env.msg.sender;
        ev.schema_name = env.msg.payload.schema().name();
        ev.schema_version = env.msg.payload.schema().version();
        ev.correlation = env.msg.correlation;
        ev.addressed_role = env.role;
        ev.dispatch_parent = env.dispatch_parent;
        ev.authored_role = std::string(env.msg.provenance.authored_role());
        ev.refusal = moved;
        told.push_back(std::move(ev));
        out.seqs.push_back(env.seq);
        if (kind == Waiting::Answer) {
            if (env.ask.present()) {
                out.ended.push_back(env.ask);
            }
            continue;
        }
        if (kind == Waiting::Ordinary && env.ask.present()) {
            asks_ended.push_back(env.ask); // its answer right stays here, with nobody to spend it
        }
        out.envelopes.push_back(WaitingEnvelopes::One{
            Message(std::move(env.msg.payload), WeaveId{}, WeaveId{}, env.msg.correlation),
            kind == Waiting::Notice ? std::string{} : env.role,
            kind == Waiting::Notice ? env.msg.provenance.kind() : Provenance::Kind::None});
    }
    for (const AskFacts& ask : asks_ended) {
        from.tell_ask_ended(ask, AskEnding::RespondentRemoved, 0);
    }
    for (AskFacts& ask : from.kept_.move_requester(id, where)) {
        out.ended.push_back(std::move(ask));
    }
    // Told last, once the bus says what it now holds: an observer may read it, or speak.
    for (const BusEvent& ev : told) {
        from.emit(ev);
    }
    return out;
}

WaitingEnvelopes WeaveTransfer::copy_waiting(const Switchboard& from, WeaveId id,
                                             const Readable& readable) {
    WaitingEnvelopes out;
    const Switchboard::WeaveRecord* weave = from.find(id);
    if (weave == nullptr) {
        return out;
    }
    for (const Switchboard::Envelope& env : from.queue_) {
        const bool for_it =
            env.role.empty()
                ? env.target == id
                : std::find(weave->roles.begin(), weave->roles.end(), env.role) !=
                      weave->roles.end();
        if (!for_it || env.admission.present || env.answer_target.present ||
            env.msg.provenance.dispatch_refused() || env.msg.provenance.ask_ended() ||
            (readable && !readable(env.msg.payload.schema()))) {
            continue;
        }
        if (env.gated) {
            const Switchboard::WeaveRecord* author = from.find(env.msg.sender);
            if (!env.msg.sender.valid() || author == nullptr || !author->alive ||
                author->life != env.sender_life || author->sealed_by.valid() ||
                !detail::speech_permitted(author->grant.live(), author->delegated,
                                          env.msg.payload, env.target, env.role)) {
                continue;
            }
        }
        out.envelopes.push_back(WaitingEnvelopes::One{
            Message(env.msg.payload, WeaveId{}, WeaveId{}, env.msg.correlation), env.role,
            Provenance::Kind::None});
        out.seqs.push_back(env.seq);
    }
    return out;
}

void WeaveTransfer::deliver_waiting(Switchboard& to, WeaveId id, WaitingEnvelopes waiting) {
    const Switchboard::WeaveRecord* weave = to.find(id);
    if (weave == nullptr) {
        return;
    }
    const std::uint64_t life = weave->life;
    const std::uint64_t incarnation = weave->incarnation;
    for (WaitingEnvelopes::One& one : waiting.envelopes) {
        if (one.notice != Provenance::Kind::None) {
            to.queue_notice(std::move(one.msg.payload), one.notice, id, life, incarnation,
                            one.msg.correlation, 0);
        } else if (!one.role.empty()) {
            (void)to.send_to_role(one.role, std::move(one.msg));
        } else {
            (void)to.send(id, std::move(one.msg));
        }
    }
    for (AskFacts& ask : waiting.ended) {
        ask.asker = id;
        ask.asker_life = life;
        ask.asker_incarnation = incarnation;
        to.tell_ask_ended(ask, AskEnding::RespondentRemoved, 0);
    }
}

} // namespace loom
