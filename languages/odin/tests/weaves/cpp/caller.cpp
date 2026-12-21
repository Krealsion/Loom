// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The C++ twin of tests/weaves/odin/caller.
#include "shapes.hpp"

#include <zen/kernel/export.hpp>

class Caller : public loom::WeaveBase<Caller, twin::Calls, loom::Accept<twin::Go>> {
public:
    void on(const twin::Go& go, loom::Mail& mail) {
        const loom::Called<twin::Sum> r = mail.call<twin::Sum>(go.role, twin::Add{go.seq, 1});
        state_.answers.push_back(r ? r->value : 0);
        state_.refusals.push_back(static_cast<std::int64_t>(r.refusal()));
    }
};
ZEN_EXPORT_WEAVE(Caller)
