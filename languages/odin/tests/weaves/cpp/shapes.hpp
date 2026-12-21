// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The shapes the witnesses' C++ weaves speak, each the twin of tests/weaves/odin/shapes's: the
// same name, version and fields, so the same content id.
#pragma once

#include <zen/weave.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace twin {

struct Ping { std::int64_t seq = 0; ZEN_SHAPE(Ping, 1, ZEN_FIELD(seq)); };
struct Pong { std::int64_t seq = 0; ZEN_SHAPE(Pong, 1, ZEN_FIELD(seq)); };
struct Go {
    std::string role;
    std::int64_t seq = 0;
    std::string as_role;
    ZEN_SHAPE(Go, 1, ZEN_FIELDS(role, seq, as_role));
};
struct Try { std::int64_t act = 0; std::int64_t target = 0; ZEN_SHAPE(Try, 1, ZEN_FIELDS(act, target)); };
struct Bump { std::int64_t by = 0; ZEN_SHAPE(Bump, 1, ZEN_FIELD(by)); };
struct Add { std::int64_t a = 0; std::int64_t b = 0; ZEN_SHAPE(Add, 1, ZEN_FIELDS(a, b)); };
struct Sum { std::int64_t value = 0; ZEN_SHAPE(Sum, 1, ZEN_FIELD(value)); };
struct Setup {
    std::int64_t start = 0;
    std::string label;
    ZEN_SHAPE(Setup, 1, ZEN_FIELDS(start, label));
};

struct Mark {
    std::int64_t at = 0;
    std::vector<std::string> tags;
    ZEN_SHAPE(Mark, 1, ZEN_FIELDS(at, tags));
};
struct Moved { double dx = 0; ZEN_SHAPE(Moved, 1, ZEN_FIELD(dx)); };
struct Step {
    std::variant<Moved, std::monostate> is;
    ZEN_UNION(Step, 1, is, "Moved", "Stopped");
};
enum class Color { red, green, blue };
ZEN_ENUM(Color, 1, red, green, blue);

struct Count {
    std::int64_t handled = 0;
    std::string authored;
    std::string addressed;
    bool turn_known = false;
    ZEN_SHAPE(Count, 1, ZEN_FIELDS(handled, authored, addressed, turn_known));
};
struct Heard {
    std::int64_t asked = 0, refused = 0, answered = 0, unsolicited = 0, ended = 0;
    ZEN_SHAPE(Heard, 1, ZEN_FIELDS(asked, refused, answered, unsolicited, ended));
};
struct Outcomes {
    std::vector<std::int64_t> acts, queued, refusals;
    ZEN_SHAPE(Outcomes, 1, ZEN_FIELDS(acts, queued, refusals));
};
struct Made {
    std::int64_t count = 0;
    std::string label;
    std::optional<std::string> note;
    std::vector<Mark> marks;
    Step step;
    Color color = Color::red;
    loom::Bytes raw;
    ZEN_SHAPE(Made, 1, ZEN_FIELDS(count, label, note, marks, step, color, raw));
};
struct Calls {
    std::vector<std::int64_t> answers, refusals;
    ZEN_SHAPE(Calls, 1, ZEN_FIELDS(answers, refusals));
};

// A ticket's refusal as the Odin layer numbers its Refusal_Reason, so both twins keep one number.
inline std::int64_t refusal_code(const loom::Ticket& t) {
    switch (t.refusal) {
    case loom::RefusalReason::PendingPerSender: return 1;
    case loom::RefusalReason::RoleAuthorshipDenied: return 2;
    case loom::RefusalReason::AskEndedNotAccepted: return 3;
    default: return 0;
    }
}

} // namespace twin
