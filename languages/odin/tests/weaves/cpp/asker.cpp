// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The C++ twin of tests/weaves/odin/asker.
#include "shapes.hpp"

#include <zen/kernel/export.hpp>

class Asker : public loom::WeaveBase<Asker, twin::Heard,
                                     loom::Accept<twin::Go, twin::Pong, loom::AskEnded>,
                                     loom::Emit<twin::Ping>> {
public:
    void on(const twin::Go& go, loom::Mail& mail) {
        const loom::Ticket t = go.as_role.empty()
                                   ? mail.ask_role(go.role, twin::Ping{go.seq})
                                   : mail.as_role(go.as_role).ask_role(go.role, twin::Ping{go.seq});
        if (t.valid()) {
            ++state_.asked;
        } else {
            ++state_.refused;
        }
    }
    void on(const twin::Pong&, loom::Mail& mail) {
        if (mail.answers_ask()) {
            ++state_.answered;
        } else {
            ++state_.unsolicited;
        }
    }
    void on(const loom::AskEnded&, loom::Mail& mail) {
        if (mail.ask_ended()) {
            ++state_.ended;
        }
    }
};
ZEN_EXPORT_WEAVE(Asker)
