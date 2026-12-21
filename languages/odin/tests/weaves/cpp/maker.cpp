// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The C++ twin of tests/weaves/odin/maker.
#include "shapes.hpp"

#include <zen/kernel/export.hpp>

#include <stdexcept>

class Maker : public loom::WeaveBase<Maker, twin::Made, loom::Accept<twin::Bump>,
                                     loom::Emit<twin::Sum>, loom::Claims<>,
                                     loom::Provides<twin::Add>> {
public:
    ZEN_MADE_WITH(twin::Setup);
    ZEN_ASK(.network = true, .roles = {"storage"});

    explicit Maker(const twin::Setup& setup) {
        if (setup.start < 0) {
            throw std::invalid_argument("a start below zero");
        }
        state_.count = setup.start;
        state_.label = setup.label;
        state_.color = twin::Color::green;
        state_.step.is = twin::Moved{0.5};
        state_.marks = {twin::Mark{1, {}}, twin::Mark{2, {"x", "y"}}};
        state_.raw = {0, 255, 7};
    }
    void on(const twin::Bump& bump, loom::Mail&) {
        state_.count += bump.by;
        state_.note = "bumped";
        state_.step.is = std::monostate{};
        state_.color = twin::Color::blue;
    }
    static twin::Sum provide(const twin::Add& a) { return twin::Sum{a.a + a.b}; }
    loom::LifecyclePolicy policy_config() const { return loom::LifecyclePolicy{2, false}; }
};
ZEN_EXPORT_WEAVE(Maker)
