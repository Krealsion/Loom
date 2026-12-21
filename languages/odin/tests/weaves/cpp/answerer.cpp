// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The C++ twin of tests/weaves/odin/answerer.
#include "shapes.hpp"

#include <zen/kernel/export.hpp>

class Answerer : public loom::WeaveBase<Answerer, twin::Count, loom::Accept<twin::Ping>,
                                        loom::Emit<twin::Pong>> {
public:
    void on(const twin::Ping& ping, loom::Mail& mail) {
        ++state_.handled;
        state_.authored = std::string(mail.authored_role());
        state_.addressed = std::string(mail.addressed_role());
        state_.turn_known = mail.turn_ms().has_value();
        mail.answer(twin::Pong{ping.seq});
        mail.publish(twin::Pong{-ping.seq});
    }
};
ZEN_EXPORT_WEAVE(Answerer)
