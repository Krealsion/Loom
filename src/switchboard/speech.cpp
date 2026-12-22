// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// Whether a weave may say one message: speech.hpp says who asks it.

#include "../detail/speech.hpp"

#include <zen/serialize.hpp>
#include <zen/switchboard/transfer.hpp>

#include <cstdint>
#include <vector>

namespace loom::detail {

namespace {

// The shapes the Any fields of a value hold, however deep, each once a visit, as the value's
// own shapes declare its fields. A weave nests only a shape it may itself send, so each is asked
// of the sender's authority as the payload's own shape is. The walk stops after as many visits
// as a decode would materialise cells: a value that large is the gate's TooLarge, which runs
// after this and sees it whole.
void cell_open_shapes(const Cell& c, const TypeRef& t, std::vector<const Schema*>& out,
                      std::uint64_t& visits);

void open_shapes(const Value& v, std::vector<const Schema*>& out, std::uint64_t& visits) {
    if (visits == 0) {
        return;
    }
    --visits;
    const std::vector<Field>& fields = v.schema().fields();
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const Cell* c = v.at(i);
        if (c != nullptr && fields[i].carries) {
            cell_open_shapes(*c, fields[i].type, out, visits);
        }
    }
}

void cell_open_shapes(const Cell& c, const TypeRef& t, std::vector<const Schema*>& out,
                      std::uint64_t& visits) {
    switch (t.kind) {
    case Kind::Any:
        if ((c.kind() == Kind::Message || c.kind() == Kind::Union) && c.as_message()) {
            out.push_back(&c.as_message()->schema());
            open_shapes(*c.as_message(), out, visits);
        }
        return;
    case Kind::Message:
    case Kind::Union:
        if ((c.kind() == Kind::Message || c.kind() == Kind::Union) && c.as_message()) {
            open_shapes(*c.as_message(), out, visits);
        }
        return;
    case Kind::List:
        if (c.kind() == Kind::List) {
            for (const Cell& e : c.as_list()) {
                if (visits == 0) {
                    return;
                }
                cell_open_shapes(e, *t.element, out, visits);
            }
        }
        return;
    case Kind::Int:
    case Kind::Float:
    case Kind::Text:
    case Kind::Bool:
    case Kind::Bytes:
        return;
    }
}

} // namespace

bool speech_permitted(const LiveAuthority& base, const LiveAuthority& delegated,
                      const Value& payload, WeaveId target, const std::string& role) {
    const auto may_send = [&](const std::string& name, std::uint32_t version) {
        if (host_only_shape(name)) {
            return false;
        }
        return role.empty() ? effective_permits(base, delegated, name, version, target)
                            : effective_permits_role(base, delegated, name, version, role);
    };
    if (!may_send(payload.schema().name(), payload.schema().version())) {
        return false;
    }
    if (!payload.schema().reaches_open()) {
        return true;
    }
    std::vector<const Schema*> nested;
    std::uint64_t visits = kMaxDecodedCells;
    open_shapes(payload, nested, visits);
    for (const Schema* s : nested) {
        if (!may_send(s->name(), s->version())) {
            return false;
        }
    }
    return true;
}

} // namespace loom::detail
