// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#ifndef LOOM_SRC_KERNEL_WASM_BOX_HPP
#define LOOM_SRC_KERNEL_WASM_BOX_HPP

// The kernel's WebAssembly backend (LOOM_ENABLE_WASM): a weave built as a wasm32 module, run by
// Wasmtime inside the host's process and driven through the same `ZenWeaveAbi` a native image
// hands the kernel. The module's only reach is the host table's doors, as imports; every other
// import is refused when the module is opened, and no WASI implementation is linked.
// docs/reference/kernel.md#a-weave-built-as-a-webassembly-module

#include <zen/kernel/abi.h>
#include <zen/switchboard/grant.hpp>

#include <cstdint>
#include <memory>
#include <string>

namespace loom::detail {

/// One compiled module: shared by every image opened from the same bytes, and kept while a
/// recent open may still want it (`kBoxModulesKept`), so unloading and loading the same file
/// again compiles nothing.
class BoxModule;

/// The steps a module may take in one entry from the host (Wasmtime's fuel): one run of the
/// module the host starts. Reaching it traps the instance. Steps count the module's own
/// instructions, never the host's work at a door, so they bound an entry's time only between
/// doors: `kBoxEntryMilliseconds` bounds it at them.
inline constexpr std::uint64_t kBoxStepsPerEntry = 200'000'000;
/// How long one entry may last on the host's steady clock before the next import the module
/// calls traps the instance. The clock is read at every import, since an import is the host's
/// work and costs the module one step however long it takes. A module that calls no import is
/// ended by its steps alone.
inline constexpr std::int64_t kBoxEntryMilliseconds = 2000;
/// The linear memory a box may grow to when its grant names no memory (`ResourceLimits`). A
/// box's memory bound is also what the host holds of one entry's writes to its sinks, and of one
/// reading for it.
inline constexpr std::int64_t kBoxDefaultMemoryBytes = std::int64_t{64} << 20;
/// What a module may write to its standard output and error in one entry; the rest is counted.
/// Also the most the box repeats of one name or message a module or the runtime gives it.
inline constexpr std::size_t kBoxLogBytes = 4096;
/// The longest role or shape name a module may hand a door, terminator excluded.
inline constexpr std::size_t kBoxMaxNameBytes = 4096;
/// Compiled modules kept after their last image closed, most recently opened first.
inline constexpr std::size_t kBoxModulesKept = 8;
/// The reloads a box gives an instance after traps, whatever larger budget its weave's own
/// lifecycle policy names.
inline constexpr std::int64_t kBoxMaxReloads = 16;
/// The largest module file a box opens. A larger one is refused before it is read whole.
inline constexpr std::size_t kBoxMaxModuleBytes = std::size_t{64} << 20;
/// The imports a refusal names; a module importing more that a box never grants is told how many.
inline constexpr std::size_t kBoxImportsNamed = 8;

/// What a boxed weave is between two entries, for a box of the same module that another copy of
/// Loom opens (`box_carry`, `box_settle`): its memory, byte for byte, and what the host keeps
/// beside it. A module that keeps more than that from one entry to the next is refused by
/// `box_carry`: a global its code changes beside the stack pointer (its memory is the one a store
/// has). A table's entries are not looked at: a module that changes its own, as no C or C++ of a
/// weave does, is given its file's.
struct BoxCarried {
    std::string digest;     ///< the SHA-256 of the module's bytes
    std::string memory;
    std::int32_t weave = 0; ///< the weave's address in it
    std::int64_t reloads = 0;
    std::string last_good; ///< its last held state, for a revival after a trap
    bool have_good = false;
    std::string made_with;
    bool made = false;
};

/// Read `instance` out, which goes on as it was. False with `why` for one that is quarantined, or
/// whose module keeps more than its memory from one entry to the next.
bool box_carry(const void* instance, BoxCarried& out, std::string& why);

/// A box of `module` whose weave is the one carried: none is made, and what the module's static
/// initialisation wrote is written over. Null with `why` when the module is another, or the
/// memory none of its. Whether the memory is more than its grant here gives is `box_mount`'s.
void* box_settle(const std::shared_ptr<BoxModule>& module, const BoxCarried& from,
                 std::string& why);

/// Let go of the modules kept and of the runtime, which the next open makes again. False when an
/// image or a weave still holds a module: then the runtime stays.
bool box_rest();

/// Open the module at `path`: refuse a file past `kBoxMaxModuleBytes` and every import outside
/// the box's set, by name, before anything is compiled; compile it (or find it compiled); then
/// make one throwaway instance to read the ABI version it was built against. Null with `error`
/// set on any refusal; no instance of the weave exists either way.
std::shared_ptr<BoxModule> box_open(const std::string& path, std::string& error);

/// The descriptor every boxed instance is driven through. Its `create` slot refuses: a boxed
/// instance is made by `box_create`, which knows its module.
const ZenWeaveAbi* box_abi() noexcept;

/// Make one instance of the module's weave in a store of its own; null when the weave refused
/// its making or the module trapped, with its words in `refusal`.
void* box_create(const std::shared_ptr<BoxModule>& module, ZenByteSink refusal);

/// As `box_create`, the weave made with `value`, bytes the host admitted against the shape the
/// module declares; a module built before the creation value makes nothing with one.
void* box_create_with(const std::shared_ptr<BoxModule>& module, ZenByteSink refusal,
                      const std::uint8_t* value, std::size_t len);

/// The shape the module's weave declares it is made with, written to `sink` from a throwaway
/// instance in which no weave is made; nothing for a module made with none, or one built before
/// the creation value.
ZenStatus box_describe_creation(const std::shared_ptr<BoxModule>& module, ZenByteSink sink);

/// One of the functions the module's weave provides, run in a store of its own, made for this
/// call and dropped after it: no weave is made in it, it is held to the box's default memory, and
/// every door refuses there, so the function can reach no weave, its own included, and nothing
/// outlives the call. Its whole run, its module's start included, is one entry; called from a
/// boxed weave's entry it has the steps and the time that entry has left, and what it spends is
/// spent of that entry's. The answer goes to `answer`, a failure's words, a trap's included, to
/// `words`.
ZenStatus box_provide(const std::shared_ptr<BoxModule>& module, const std::uint8_t* argument,
                      std::size_t len, ZenByteSink answer, ZenByteSink words);

/// Project `grant` onto the instance's box, or refuse in `why` the parts it cannot carry: the
/// box gives memory from `ResourceLimits` and reaches nothing outside the host's doors, so an OS
/// capability, a filesystem level or a cpu share is refused, never narrowed.
bool box_mount(void* instance, const Grant& grant, std::string& why);

/// What `Kernel::containment` says of a boxed instance, from what the box imposes on it now: the
/// memory, the steps and the time it is held to, the reach it is refused, its reloads after a
/// trap or its quarantine, and the tier's honest scope.
/// docs/reference/capabilities.md#the-box-a-weave-built-as-a-webassembly-module
std::string box_containment(const void* instance);

/// Process-wide counts of the backend's work, for `kernel_lifetime_counts()`.
struct BoxCounts {
    std::uint64_t modules_compiled = 0;
    std::uint64_t stores_opened = 0;
    std::uint64_t stores_closed = 0;
};
BoxCounts box_counts() noexcept;

} // namespace loom::detail

#endif // LOOM_SRC_KERNEL_WASM_BOX_HPP
