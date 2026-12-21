// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#ifndef ZEN_SRC_SWITCHBOARD_SPEECH_HPP
#define ZEN_SRC_SWITCHBOARD_SPEECH_HPP

// Whether a weave may say one message: the question delivery asks of the author of every envelope
// a weave queued, and the one a weave leaving for another bus asks of each envelope waiting for it,
// since the author stays behind and no later delivery could ask it (zen/switchboard/transfer.hpp).
// One answer for both, so leaving widens nothing that delivery would refuse.

#include <zen/switchboard/grant.hpp>
#include <zen/value.hpp>

#include <string>

namespace loom::detail {

/// Whether an author holding `base` and `delegated` may send `payload` to `target`, or, when
/// `role` is not empty, to `role` (GATE-05: baseline union delegated, read now). The payload's own
/// shape is asked, and so is every shape an Any field of it holds, however deep: a weave nests
/// only a shape it may itself send to the same destination, so an open field is never a way
/// around a send rule. A shape only a host speaks (`host_only_shape`) is no weave's to send,
/// whatever its grant says.
bool speech_permitted(const LiveAuthority& base, const LiveAuthority& delegated,
                      const Value& payload, WeaveId target, const std::string& role);

} // namespace loom::detail

#endif // ZEN_SRC_SWITCHBOARD_SPEECH_HPP
