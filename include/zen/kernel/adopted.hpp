// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss
#ifndef ZEN_KERNEL_ADOPTED_HPP
#define ZEN_KERNEL_ADOPTED_HPP

#include <zen/switchboard/transfer.hpp>
#include <zen/weave/shape.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace loom {

/// What a host's bus publishes, once, when its Kernel adopts a weave another Kernel released
/// (`Kernel::adopt`), for any participant that accepts it and wants to know; it is sent to nobody
/// in particular. The host publishes it, from no sender. No weave can: the bus refuses it from
/// any weave, whatever its grant, nested in an open field too (`kAdoptedShape`).
/// docs/reference/kernel.md#handing-a-weave-to-another-kernel
struct Adopted {
    std::string name;               ///< the name it is loaded under here
    std::vector<std::string> roles; ///< the roles it holds here, in order
    /// The giving Kernel's identity, canonical unsigned decimal, since Loom's wire Int is signed.
    std::string giver;
    std::string kind; ///< "move": the weave itself came; "copy": a new instance of it

    using ZenSelf = Adopted;
    static constexpr const char* zen_name = kAdoptedShape;
    static constexpr std::uint32_t zen_version = 1;
    template <int ZenLazy = 0>
    static auto zen_fields() {
        return std::make_tuple(ZEN_FIELD(name), ZEN_FIELD(roles), ZEN_FIELD(giver),
                               ZEN_FIELD(kind));
    }
};

} // namespace loom

#endif // ZEN_KERNEL_ADOPTED_HPP
