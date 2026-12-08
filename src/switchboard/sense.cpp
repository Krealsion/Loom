// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The words of the Senses' vocabulary: zen/switchboard/sense.hpp says what each one means.

#include <zen/switchboard/sense.hpp>

namespace loom {

const char* name_of(SenseRefusal r) noexcept {
    switch (r) {
    case SenseRefusal::None:
        return "None";
    case SenseRefusal::NoClaim:
        return "NoClaim";
    case SenseRefusal::NotAuthorized:
        return "NotAuthorized";
    case SenseRefusal::Undeclared:
        return "Undeclared";
    case SenseRefusal::RoleNotHeld:
        return "RoleNotHeld";
    case SenseRefusal::GateRefused:
        return "GateRefused";
    case SenseRefusal::OtherDefinition:
        return "OtherDefinition";
    }
    return "?";
}

} // namespace loom
