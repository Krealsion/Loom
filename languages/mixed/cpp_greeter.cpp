// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The C++ greeter, role `cpp.greeter`: the Odin greeter's twin, speaking the same shapes. It
// answers a Greet at once, and a Relay by asking the greeter the Relay names and answering with
// what that one said, its answer right deferred until the far answer comes.

#include <zen/kernel/export.hpp>
#include <zen/weave.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <utility>

struct Greet {
    std::string name;
    ZEN_SHAPE(Greet, 1, ZEN_FIELD(name));
};
struct Greeting {
    std::string text;
    ZEN_SHAPE(Greeting, 1, ZEN_FIELD(text));
};
struct Relay {
    std::string name;
    std::string to;
    ZEN_SHAPE(Relay, 1, ZEN_FIELDS(name, to));
};
struct Greeter {
    std::int64_t greeted = 0;
    std::int64_t relayed = 0;
    ZEN_SHAPE(Greeter, 1, ZEN_FIELDS(greeted, relayed));
};

class CppGreeter : public loom::WeaveBase<CppGreeter, Greeter,
                                          loom::Accept<Greet, Relay, Greeting, loom::AskEnded>,
                                          loom::Emit<Greeting, Greet>> {
public:
    void on(const Greet& greet, loom::Mail& mail) {
        ++state_.greeted;
        mail.answer(Greeting{"hello " + greet.name + ", from C++"});
    }
    void on(const Relay& relay, loom::Mail& mail) {
        loom::DeferredAnswer right = mail.defer_answer();
        if (!right.valid()) {
            return; // asked by no one who can be answered
        }
        const std::uint64_t correlation = ++next_;
        const loom::Ticket t = mail.ask_role(relay.to, Greet{relay.name}, correlation);
        if (!t.valid()) {
            loom::answer_deferred(right, mail, Greeting{"C++ could not ask " + relay.to});
            return;
        }
        pending_.emplace(correlation, Pending{t.seq, std::move(right)});
    }
    void on(const Greeting& greeting, loom::Mail& mail) {
        if (!mail.answers_ask()) {
            return; // not the answer to an ask of this weave's
        }
        const auto p = pending_.find(mail.correlation());
        if (p == pending_.end()) {
            return;
        }
        loom::answer_deferred(p->second.right, mail, Greeting{"C++ relays: " + greeting.text});
        pending_.erase(p);
        ++state_.relayed;
    }
    void on(const loom::AskEnded& ended, loom::Mail& mail) {
        if (!mail.ask_ended()) {
            return;
        }
        for (auto p = pending_.begin(); p != pending_.end(); ++p) {
            if (p->second.attempt == ended.ended_attempt().seq) {
                loom::answer_deferred(p->second.right, mail,
                                      Greeting{"C++'s ask of " + ended.role + " ended unanswered"});
                pending_.erase(p);
                return;
            }
        }
    }

private:
    struct Pending {
        std::uint64_t attempt;
        loom::DeferredAnswer right;
    };
    std::uint64_t next_ = 0;
    std::map<std::uint64_t, Pending> pending_;
};
ZEN_EXPORT_WEAVE(CppGreeter)
