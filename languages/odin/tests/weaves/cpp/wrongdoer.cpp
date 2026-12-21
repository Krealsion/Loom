// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The C++ twin of tests/weaves/odin/wrongdoer.
#include "shapes.hpp"

#include <zen/kernel/export.hpp>

class Wrongdoer : public loom::WeaveBase<Wrongdoer, twin::Outcomes,
                                         loom::Accept<twin::Try, twin::Ping>,
                                         loom::Emit<twin::Ping, twin::Pong>> {
public:
    void on(const twin::Try& t, loom::Mail& mail) {
        const loom::WeaveId target{static_cast<std::uint64_t>(t.target)};
        switch (t.act) {
        case 1: record(1, mail.send(target, twin::Ping{1})); break;
        case 3: record(3, mail.ask(target, twin::Ping{3})); break;
        case 4: record(4, mail.as_role("nobody").send(target, twin::Ping{4})); break;
        default: break;
        }
    }
    void on(const twin::Ping& ping, loom::Mail& mail) {
        record(2, mail.answer(twin::Pong{ping.seq}));
        record(2, mail.answer(twin::Pong{ping.seq}));
    }

private:
    void record(std::int64_t act, const loom::Ticket& t) {
        state_.acts.push_back(act);
        state_.queued.push_back(t.valid() ? 1 : 0);
        state_.refusals.push_back(twin::refusal_code(t));
    }
};
ZEN_EXPORT_WEAVE(Wrongdoer)
