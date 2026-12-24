// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#include <zen/kernel/kernel.hpp>

#include "../detail/sha256.hpp"
#include "../host/secure_random.hpp"
#include "crossing.hpp"

#include <zen/content_id.hpp>
#include <zen/kernel/adopted.hpp>
#include <zen/kernel/making_words.hpp>
#include <zen/kernel/schema_codec.hpp>
#include <zen/serialize.hpp>
#include <zen/value.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include "windows_loader.hpp"

#include <windows.h>
#else
#include "posix_loader.hpp"

#include <dlfcn.h>
#endif

#if defined(LOOM_ENABLE_WASM)
#include "wasm_box.hpp"
#endif

namespace loom {

namespace {

/// The host-side lifetime ledger behind `kernel_lifetime_counts()`. Process-wide,
/// monotonic, single-threaded like everything else here, and read by nothing that
/// makes a decision.
KernelLifetimeCounts& ledger() noexcept {
    static KernelLifetimeCounts counts;
    return counts;
}

// ---- platform loader ------------------------------------------------------

// Each platform's loader file says how a weave is opened there and what a refusal says. Both
// answer for the file at the path as it is now, though the platform hands back an image it holds
// under that path from a file since replaced. The POSIX one says which images of the host's own it
// shares without knowing their file.
void* lib_open(const std::string& path, std::string& error) {
#if defined(_WIN32)
    // The Windows backend (see Kernel::containment_note).
    return detail::windows_open_library(path, error);
#else
    return detail::posix_open_library(path, error);
#endif
}

// Wrapped, so the ledger counts every successful open at the one place opening
// happens rather than at each of its callers.
void* lib_open_counted(const std::string& path, std::string& error) {
    void* h = lib_open(path, error);
    if (h != nullptr) {
        ++ledger().libraries_opened;
    }
    return h;
}

void* lib_symbol(void* handle, const char* name) {
#if defined(_WIN32)
    return reinterpret_cast<void*>(::GetProcAddress(static_cast<HMODULE>(handle), name));
#else
    return ::dlsym(handle, name);
#endif
}

void lib_close(void* handle) {
    if (handle == nullptr) {
        return;
    }
    ++ledger().libraries_closed;
#if defined(_WIN32)
    ::FreeLibrary(static_cast<HMODULE>(handle));
#else
    detail::posix_close_library(handle);
#endif
}

// Destroying a library instance goes through here and nowhere else, so the
// ledger's "the host called destroy" count is complete by construction. The
// host is the ONLY caller of abi->destroy, which is what makes counting these
// calls a real proof that no instance is destroyed twice.
void destroy_instance(const ZenWeaveAbi* abi, void* instance) {
    if (abi == nullptr || instance == nullptr) {
        return;
    }
    ++ledger().instances_destroyed;
    abi->destroy(instance);
}

/// Does the file at `path` begin as a WebAssembly module does (`\0asm`)? Asked before anything
/// opens it as a library, so a module is never handed to the platform's loader.
bool is_wasm_module(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    char magic[4] = {};
    return in.read(magic, sizeof magic) && std::memcmp(magic, "\0asm", sizeof magic) == 0;
}

std::string_view as_view(const std::uint8_t* data, std::size_t len) {
    return std::string_view(reinterpret_cast<const char*>(data), len);
}

// Does a published accept-set declare this shape? The one place the question is
// answered, so query_role and accepts() cannot drift apart on what "declares"
// means. (name, version) is the identity routing selects a door by.
bool declares(const std::vector<std::shared_ptr<const Schema>>& accept,
              const std::string& shape_name, std::uint32_t shape_version) {
    for (const auto& s : accept) {
        if (s && s->name() == shape_name && s->version() == shape_version) {
            return true;
        }
    }
    return false;
}

// The comparable identity of one published schema. Reload's accepted-contract
// check compares SETS of these: name and version are what routing selects on,
// content_id is what the shape actually says.
using SchemaIdentity = std::tuple<std::string, std::uint32_t, ContentId>;

std::vector<SchemaIdentity> identities(const std::vector<std::shared_ptr<const Schema>>& schemas) {
    std::vector<SchemaIdentity> out;
    out.reserve(schemas.size());
    for (const auto& s : schemas) {
        if (s) {
            out.emplace_back(s->name(), s->version(), s->content_id());
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

// Exact set equality, order-independent: same count, nothing missing, nothing
// added, nothing changed behind the same (name, version). Sorting rather than
// hashing keeps duplicates significant — two declarations of one shape is not
// the same contract as one, and pretending otherwise would be a quiet widening.
bool same_accepted_contract(const std::vector<std::shared_ptr<const Schema>>& a,
                            const std::vector<std::shared_ptr<const Schema>>& b) {
    return identities(a) == identities(b);
}

// Resolve the descriptor exported by a loaded library and read it into `out` as this host reads
// it (zen/kernel/descriptor.hpp): false, with `error` naming what it needs, for one this host
// does not load.
bool fetch_abi(void* lib, ZenWeaveAbi& out, std::string& error) {
    void* sym = lib_symbol(lib, "zen_weave_abi");
    if (sym == nullptr) {
        error = "library does not export zen_weave_abi";
        return false;
    }
    using AbiFn = const ZenWeaveAbi* (*)(void);
    AbiFn fn = nullptr;
    std::memcpy(&fn, &sym, sizeof(fn)); // object->function pointer, the -Wpedantic-clean way
    const ZenWeaveAbi* abi = fn();
    if (abi == nullptr) {
        error = "zen_weave_abi returned null";
        return false;
    }
    return detail::read_descriptor(abi, out, error);
}

// ---- host callbacks the library calls during handle() ---------------------

// Binds a running delivery so the library's emitted messages are resolved, gated,
// and routed exactly as a native Weave's are. `gated` is the per-delivery
// WeaveBus (it stamps the loaded Weave's id and authorizes against its grant);
// `sb` is the Switchboard, used only for the read-only schema resolution. Valid
// only for the duration of the handle() call.
struct HostCtx {
    loom::Bus* gated;
    loom::Switchboard* sb;
    /// WHO IS SPEAKING (MSG-02). The gated Bus stamps this on everything it
    /// routes, but a seam rejection never reaches the routing path — so the
    /// diagnostic needs the id here to name the artifact that attempted the
    /// emission. It is the host's own record, never anything the library says.
    loom::WeaveId self;
};

/// Report a seam rejection to the host's diagnostics, and return the status the library is
/// given: the one place, so every `resolve_schema`/`admit` failure below reports. `target` is
/// invalid wherever the emission named no target (see RefusalReason::SeamUnresolved: a
/// fabricated one would be worse). `to_role` is the role the library named, empty on every
/// door that named none: the address it was going to, never a resolution (MSG-08).
ZenStatus seam_reject(HostCtx* h, const loom::Unverified& u, loom::WeaveId target,
                      const loom::Refusal& refusal, std::string_view to_role = {}) {
    h->sb->note_seam_refusal(h->self, target, u.claimed_name(), u.claimed_version(), refusal,
                             to_role);
    return refusal.reason == loom::RefusalReason::SeamUnresolved ? ZEN_ERR_UNKNOWN_SCHEMA
                                                                 : ZEN_ERR_REFUSED;
}

/// A sender whose waiting room is spent (`Switchboard::pending_speech`) is refused before its
/// bytes are decoded: nothing it sends could wait, so the host builds nothing for it. Said on the
/// tap as the bus says it, and the library is told the waiting bound. docs/reference/bounds.md
bool room_spent(HostCtx* h, const loom::Unverified& u, loom::WeaveId target,
                std::string_view to_role = {}) {
    const std::optional<loom::Refusal> refused = h->sb->pending_speech().refuses_now(h->self);
    if (!refused) {
        return false;
    }
    h->sb->note_seam_refusal(h->self, target, u.claimed_name(), u.claimed_version(), *refused,
                             to_role);
    return true;
}

/// A publication that resolves to nothing is unheard, not refused (MSG-08). A weave's
/// accept-set is claimed for exactly as long as its record exists (LIFE-08) and `fanout`
/// selects by that (name, version), so `resolve_schema` returning null proves zero
/// recipients, which a native publication to no listeners meets silently too. A gate refusal
/// after resolution, and every addressed door, stay loud: somebody should have received it.
/// The library's status is unchanged; only the host's diagnostic is withheld.
constexpr ZenStatus kUnheardPublication = ZEN_ERR_UNKNOWN_SCHEMA;

/// The two seam refusals, named once.
inline loom::Refusal seam_unresolved() {
    return loom::Refusal{loom::RefusalReason::SeamUnresolved, {}};
}
inline loom::Refusal seam_gate_refused(const loom::Admission& a) {
    return loom::Refusal{loom::RefusalReason::GateRefused, a.first_error()};
}

} // namespace

// ---- one open dynamic library, owned by everybody who could still need it ----

/// One open image (a library, or a WebAssembly module under LOOM_ENABLE_WASM), closed exactly
/// once by the last holder to let go: the Kernel's Loaded record while it owns the artifact name,
/// and the HostAdapter while an instance built from it exists. Neither copyable nor movable: this
/// object is the image's identity. `abi`, `create`, `mount` and `containment` are the only places
/// the kernel tells the two kinds apart.
class LoadedLibrary {
public:
    explicit LoadedLibrary(void* handle) noexcept : handle_(handle) {}
#if defined(LOOM_ENABLE_WASM)
    explicit LoadedLibrary(std::shared_ptr<detail::BoxModule> module) noexcept
        : module_(std::move(module)) {
        ++ledger().libraries_opened;
    }
#endif
    ~LoadedLibrary() {
        if (handle_ != nullptr) {
            lib_close(handle_);
        } else {
            ++ledger().libraries_closed; // a module: its compiled code stays with the backend
        }
    }

    LoadedLibrary(const LoadedLibrary&) = delete;
    LoadedLibrary& operator=(const LoadedLibrary&) = delete;
    LoadedLibrary(LoadedLibrary&&) = delete;
    LoadedLibrary& operator=(LoadedLibrary&&) = delete;

    /// Whether it is a module, whose instances live in a box of this copy of Loom.
    bool boxed() const noexcept {
#if defined(LOOM_ENABLE_WASM)
        return module_ != nullptr;
#else
        return false;
#endif
    }

    /// What a boxed instance holds, for a box of another copy of Loom, and a box here that holds
    /// it (wasm_box.hpp); for a library's, and in a build without the backend, refused.
    bool carry(const void* instance, detail::HandOverBox& beside, std::string& memory,
               std::string& why) const {
#if defined(LOOM_ENABLE_WASM)
        if (module_) {
            detail::BoxCarried out;
            if (!detail::box_carry(instance, out, why)) {
                return false;
            }
            beside = {out.digest,        out.weave, out.reloads, out.have_good,
                      detail::as_field(out.last_good), out.made,
                      detail::as_field(out.made_with)};
            memory = std::move(out.memory);
            return true;
        }
#endif
        (void)instance, (void)beside, (void)memory;
        why = "it runs in no box";
        return false;
    }
    void* settle(const detail::HandOverBox& beside, std::string memory, std::string& why) const {
#if defined(LOOM_ENABLE_WASM)
        if (module_) {
            detail::BoxCarried from;
            from.digest = beside.digest;
            from.memory = std::move(memory);
            from.weave = static_cast<std::int32_t>(beside.weave);
            from.reloads = beside.reloads;
            from.last_good = detail::from_field(beside.last_good);
            from.have_good = beside.have_good;
            from.made_with = detail::from_field(beside.made_with);
            from.made = beside.made;
            void* const instance = detail::box_settle(module_, from, why);
            if (instance != nullptr) {
                ++ledger().instances_created;
            }
            return instance;
        }
#endif
        (void)beside, (void)memory;
        why = "the image there is no module";
        return nullptr;
    }

    /// The descriptor this image's instances are driven through, as this host reads it, or null
    /// with `error` set. A library's is read once and kept here, with the image it describes.
    const ZenWeaveAbi* abi(std::string& error) const {
#if defined(LOOM_ENABLE_WASM)
        if (module_) {
            return detail::box_abi(); // the module's own descriptor was judged when it was opened
        }
#endif
        if (!read_) {
            if (!fetch_abi(handle_, descriptor_, error)) {
                return nullptr;
            }
            read_ = true;
        }
        return &descriptor_;
    }

    /// One instance of this image's weave, made through `abi`; null when it refused its making.
    void* create(const ZenWeaveAbi* abi, ZenByteSink refusal) const {
#if defined(LOOM_ENABLE_WASM)
        if (module_) {
            return detail::box_create(module_, refusal);
        }
#endif
        return abi->create(refusal);
    }

    /// What the image declares it is made with, written to `sink`: a NULL slot, or one past the
    /// descriptor's size, writes nothing, which declares none.
    ZenStatus describe_creation(const ZenWeaveAbi* abi, ZenByteSink sink) const {
#if defined(LOOM_ENABLE_WASM)
        if (module_) {
            return detail::box_describe_creation(module_, sink);
        }
#endif
        return abi->describe_creation == nullptr ? ZEN_OK : abi->describe_creation(sink);
    }

    /// One instance made with `value`, bytes the host admitted; null when it refused its making,
    /// or when the image makes nothing with a value.
    void* create_with(const ZenWeaveAbi* abi, ZenByteSink refusal, const std::string& value) const {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(value.data());
#if defined(LOOM_ENABLE_WASM)
        if (module_) {
            return detail::box_create_with(module_, refusal, bytes, value.size());
        }
#endif
        return abi->create_with == nullptr ? nullptr
                                           : abi->create_with(refusal, bytes, value.size());
    }

    /// One of the image's functions, of its argument alone: no instance and no host table cross.
    /// A NULL slot, or one past the descriptor's size, provides nothing and fails.
    ZenStatus provide(const ZenWeaveAbi* abi, const std::string& argument, ZenByteSink answer,
                      ZenByteSink words) const {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(argument.data());
#if defined(LOOM_ENABLE_WASM)
        if (module_) {
            return detail::box_provide(module_, bytes, argument.size(), answer, words);
        }
#endif
        return abi->provide == nullptr ? ZEN_ERR
                                       : abi->provide(bytes, argument.size(), answer, words);
    }

    /// Give `instance` what its grant asks of the image itself. A library shares the host's
    /// process and takes nothing here; a box carries memory from the grant and refuses, in `why`,
    /// a grant whose reach it cannot give.
    bool mount(void* instance, const Grant& grant, std::string& why) const {
#if defined(LOOM_ENABLE_WASM)
        if (module_) {
            return detail::box_mount(instance, grant, why);
        }
#endif
        (void)instance, (void)grant, (void)why;
        return true;
    }

    /// What `Kernel::containment` says of `instance`, an instance of this image.
    std::string containment(const void* instance) const {
#if defined(LOOM_ENABLE_WASM)
        if (module_) {
            return detail::box_containment(instance);
        }
#endif
        (void)instance;
        return Kernel::containment_note();
    }

private:
    void* handle_ = nullptr;
    /// The library's descriptor as this host read it, once `read_`.
    mutable ZenWeaveAbi descriptor_{};
    mutable bool read_ = false;
#if defined(LOOM_ENABLE_WASM)
    std::shared_ptr<detail::BoxModule> module_;
#endif
};

namespace {

/// Open `path` and hand back an owner for it, or nullptr with `error` set. A WebAssembly module
/// goes to the box, or is refused in words where this kernel has none; it is never handed to the
/// platform's loader.
std::shared_ptr<LoadedLibrary> open_library(const std::string& path, std::string& error) {
    if (is_wasm_module(path)) {
#if defined(LOOM_ENABLE_WASM)
        std::shared_ptr<detail::BoxModule> module = detail::box_open(path, error);
        if (!module) {
            return nullptr;
        }
        return std::make_shared<LoadedLibrary>(std::move(module));
#else
        error = path + " is a WebAssembly module, and this Loom was built without its loader "
                       "(LOOM_ENABLE_WASM is off)";
        return nullptr;
#endif
    }
    void* handle = lib_open_counted(path, error);
    if (handle == nullptr) {
        return nullptr;
    }
    return std::make_shared<LoadedLibrary>(handle);
}

// Making an instance goes through here, keeping what a weave says when it refuses its making.
void* create_instance(const LoadedLibrary& lib, const ZenWeaveAbi* abi, MakingWords& words) {
    void* instance = lib.create(abi, words.sink());
    if (instance != nullptr) {
        ++ledger().instances_created;
    }
    return instance;
}


} // namespace

namespace {

/// What a library hands the host through a byte sink, and whether the host held all of it: a sink
/// returns nothing, so a write the host could not hold is told to the host's own caller instead.
struct HostBytes {
    std::string bytes;
    bool lost = false;
};

/// How many provided functions are running on this thread now. While one is, every host door
/// refuses: a function has no table, and a table it kept from an earlier delivery reaches nothing,
/// whatever its context points at (MSG-14).
thread_local int t_functions_running = 0;

/// One provided function's run, holding every door shut for its length.
class FunctionRunning {
public:
    FunctionRunning() noexcept { ++t_functions_running; }
    ~FunctionRunning() { --t_functions_running; }
    FunctionRunning(const FunctionRunning&) = delete;
    FunctionRunning& operator=(const FunctionRunning&) = delete;
};

/// Every host callback below runs its body through this, because no exception crosses the seam
/// (zen/kernel/abi.h): the library that called may carry its own C++ runtime, under which an
/// exception thrown here is undefined. Whatever stopped the host -- its delivery sequence
/// exhausted, an observer that threw while a refusal was recorded, memory -- reaches the library
/// as ZEN_ERR_REFUSED, the status that already says the host did not take the request. So does
/// a door called while a provided function runs, before its context is read.
template <class Body>
ZenStatus seam_guarded(Body&& body) noexcept {
    if (t_functions_running > 0) {
        return ZEN_ERR_REFUSED;
    }
    try {
        return body();
    } catch (...) {
        return ZEN_ERR_REFUSED;
    }
}

/// The library's bytes as the host holds them, or a DllBoundaryError naming the call whose bytes
/// the host could not hold.
const std::string& held_bytes(const HostBytes& out, const char* call) {
    if (out.lost) {
        throw DllBoundaryError(std::string("the host could not hold the bytes library ") + call +
                               " wrote");
    }
    return out.bytes;
}

} // namespace

extern "C" {

// Append library bytes into the host's copy, at once; no library pointer is retained. Nothing
// thrown here reaches the library's frames: a write the host cannot hold is recorded.
static void zen_host_sink(void* ctx, const std::uint8_t* data, std::size_t len) {
    auto* out = static_cast<HostBytes*>(ctx);
    try {
        out->bytes.append(reinterpret_cast<const char*>(data), len);
    } catch (...) {
        out->lost = true;
    }
}

/// What an image declares it is made with, as its `describe_creation` wrote it: empty for one
/// made with none. False with `error` when the door failed or the host could not hold what it
/// wrote, which is never read as a declaration of none.
bool declared_creation(const LoadedLibrary& lib, const ZenWeaveAbi* abi, std::string& bytes,
                       std::string& error) {
    HostBytes out;
    if (lib.describe_creation(abi, ZenByteSink{&out, &zen_host_sink}) != ZEN_OK) {
        error = "library describe_creation() failed";
        return false;
    }
    if (out.lost) {
        error = "the host could not hold the creation shape the library wrote";
        return false;
    }
    bytes = std::move(out.bytes);
    return true;
}

/// Make an instance as a load names it (docs/reference/dynamic-abi.md#the-creation-value): with
/// no value when the image declares none and the load names none, and otherwise with the value
/// the gate admitted against the declared shape, before any of the weave's code has run. Null,
/// with `error`, when the two do not meet or the gate refuses; null with `error` empty when the
/// weave refused its making, its words in `words`. `made` holds the admitted value.
void* make_instance(const LoadedLibrary& lib, const ZenWeaveAbi* abi, const Creation& creation,
                    MakingWords& words, std::optional<Value>& made, std::string& error) {
    std::string declared;
    if (!declared_creation(lib, abi, declared, error) ||
        !judge_creation(declared, creation, made, error)) {
        made.reset();
        return nullptr;
    }
    if (!made) {
        return create_instance(lib, abi, words);
    }
    void* instance = lib.create_with(abi, words.sink(), serialize(*made));
    if (instance != nullptr) {
        ++ledger().instances_created;
    } else {
        made.reset();
    }
    return instance;
}

/// A queued send is `ZEN_OK`. The waiting bound is its own status. Anything else invalid
/// on this door is `denied` (authorship on a role door, a generic refusal on an ordinary one).
static ZenStatus send_status(const loom::Ticket& t, ZenStatus denied) {
    if (t.valid()) {
        return ZEN_OK;
    }
    if (t.refusal == loom::RefusalReason::PendingPerSender) {
        return ZEN_ERR_PENDING_PER_SENDER;
    }
    return denied;
}

// A library Weave sends/publishes by handing the host serialized payload bytes.
// The host admits them through the gate (the DLL-seam boundary) before routing.
static ZenStatus zen_host_send(void* ctx, std::uint64_t target, std::uint64_t reply_to,
                               std::uint64_t correlation, const std::uint8_t* payload,
                               std::size_t len, std::uint64_t* attempt_out) {
    if (attempt_out != nullptr) { *attempt_out = 0; }
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        loom::Unverified u = loom::parse(loom::as_view(payload, len));
        std::shared_ptr<const loom::Schema> door = h->sb->resolve_schema(u.claimed_name(), u.claimed_version());
        if (!door) {
            // The one target the seam CAN honestly name: the library said where.
            return seam_reject(h, u, loom::WeaveId{target}, seam_unresolved());
        }
        if (room_spent(h, u, loom::WeaveId{target})) {
            return ZEN_ERR_PENDING_PER_SENDER;
        }
        loom::Admission a = loom::admit(u, door, h->sb->registry()); // the DLL-seam gate, host-side
        if (!a.ok()) {
            return seam_reject(h, u, loom::WeaveId{target}, seam_gate_refused(a));
        }
        // Route through the gated WeaveBus (it stamps the loaded Weave's id and
        // authorizes against its grant), exactly as a native Weave's send is.
        const loom::Ticket t = h->gated->send(loom::WeaveId{target},
                       loom::Message(std::move(a).value(), loom::WeaveId{},
                                        loom::WeaveId{reply_to}, correlation));
        if (attempt_out != nullptr) { *attempt_out = t.seq; }
        return send_status(t, ZEN_ERR_REFUSED);
    });
}

static ZenStatus zen_host_publish(void* ctx, std::uint64_t reply_to, std::uint64_t correlation,
                                  const std::uint8_t* payload, std::size_t len) {
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        loom::Unverified u = loom::parse(loom::as_view(payload, len));
        std::shared_ptr<const loom::Schema> door =
            h->sb->resolve_schema(u.claimed_name(), u.claimed_version());
        if (!door) {
            // Unresolvable means no live accepter, which means zero recipients —
            // the ordinary silent outcome of publishing into a world that is not
            // listening. See kUnheardPublication.
            return kUnheardPublication;
        }
        if (room_spent(h, u, loom::WeaveId{})) {
            return ZEN_ERR_PENDING_PER_SENDER;
        }
        loom::Admission a = loom::admit(u, door, h->sb->registry());
        if (!a.ok()) {
            return seam_reject(h, u, loom::WeaveId{}, seam_gate_refused(a));
        }
        h->gated->publish(loom::Message(std::move(a).value(), loom::WeaveId{},
                                           loom::WeaveId{reply_to}, correlation));
        return h->sb->publication_met_pending_bound() ? ZEN_ERR_PENDING_PER_SENDER : ZEN_OK;
    });
}

// A library Weave sends to a role the same way: hand the host serialized bytes + the
// role; the host admits, stamps the loaded Weave's id, and routes by role.
static ZenStatus zen_host_send_to_role(void* ctx, const char* role, std::uint64_t reply_to,
                                       std::uint64_t correlation, const std::uint8_t* payload,
                                       std::size_t len, std::uint64_t* attempt_out) {
    if (attempt_out != nullptr) { *attempt_out = 0; }
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        loom::Unverified u = loom::parse(loom::as_view(payload, len));
        std::shared_ptr<const loom::Schema> door =
            h->sb->resolve_schema(u.claimed_name(), u.claimed_version());
        if (!door) {
            // A ROLE is a destination slot, not a WeaveId, and it is resolved at
            // delivery — which never happens here. No target is named; the SLOT is,
            // because the library named it, and it is the whole address a reader has.
            return seam_reject(h, u, loom::WeaveId{}, seam_unresolved(), role);
        }
        if (room_spent(h, u, loom::WeaveId{}, role)) {
            return ZEN_ERR_PENDING_PER_SENDER;
        }
        loom::Admission a = loom::admit(u, door, h->sb->registry());
        if (!a.ok()) {
            return seam_reject(h, u, loom::WeaveId{}, seam_gate_refused(a), role);
        }
        const loom::Ticket t = h->gated->send_to_role(role, loom::Message(std::move(a).value(), loom::WeaveId{},
                                                      loom::WeaveId{reply_to}, correlation));
        if (attempt_out != nullptr) { *attempt_out = t.seq; }
        return send_status(t, ZEN_ERR_REFUSED);
    });
}

// Deferred answers (ANS-02, ANS-06). Each of these is a thin pass-through to the gated
// WeaveBus of the delivery in progress — which is what makes the token safe: the
// bus checks it against the bound participants and their exact incarnations, and
// the ctx a library can reach is only ever the one for its own live delivery.
static uint64_t zen_host_defer_answer(void* ctx) {
    // Its status is the token: 0, no conversation, whatever stopped the host (seam_guarded).
    if (t_functions_running > 0) {
        return 0;
    }
    try {
        auto* h = static_cast<HostCtx*>(ctx);
        return h->gated->make_deferred_answer().opaque_token();
    } catch (...) {
        return 0;
    }
}

static ZenStatus zen_host_answer_deferred(void* ctx, uint64_t token, const std::uint8_t* payload,
                                          std::size_t len) {
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        loom::Unverified u = loom::parse(loom::as_view(payload, len));
        std::shared_ptr<const loom::Schema> door =
            h->sb->resolve_schema(u.claimed_name(), u.claimed_version());
        if (!door) {
            // The conversation partner is bus-private; the seam never looked it up.
            return seam_reject(h, u, loom::WeaveId{}, seam_unresolved());
        }
        loom::Admission a = loom::admit(u, door, h->sb->registry()); // the DLL-seam gate, host-side as always
        if (!a.ok()) {
            return seam_reject(h, u, loom::WeaveId{}, seam_gate_refused(a));
        }
        const loom::Ticket t = h->gated->spend_deferred(
            loom::DeferredAnswer::from_host_token(token),
            loom::Message(std::move(a).value(), loom::WeaveId{}, loom::WeaveId{}, 0));
        return t.valid() ? ZEN_OK : ZEN_ERR_REFUSED;
    });
}

static ZenStatus zen_host_answer(void* ctx, const std::uint8_t* payload, std::size_t len) {
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        loom::Unverified u = loom::parse(loom::as_view(payload, len));
        std::shared_ptr<const loom::Schema> door =
            h->sb->resolve_schema(u.claimed_name(), u.claimed_version());
        if (!door) {
            return seam_reject(h, u, loom::WeaveId{}, seam_unresolved());
        }
        loom::Admission a = loom::admit(u, door, h->sb->registry()); // the DLL-seam gate, host-side as always
        if (!a.ok()) {
            return seam_reject(h, u, loom::WeaveId{}, seam_gate_refused(a));
        }
        // Straight to the gated WeaveBus of the delivery in progress — the SAME
        // trusted operation `mail.answer()` reaches natively. The host owns the
        // recipient, the correlation and the requester-target provenance; the library
        // supplied only what it wanted to say.
        const loom::Ticket t = h->gated->answer(loom::Message(std::move(a).value()));
        return t.valid() ? ZEN_OK : ZEN_ERR_REFUSED;
    });
}

static void zen_host_release_deferred(void* ctx, uint64_t token) {
    // It answers nothing, so what stopped the host stays on the host's side (seam_guarded).
    if (t_functions_running > 0) {
        return;
    }
    try {
        auto* h = static_cast<HostCtx*>(ctx);
        h->gated->release_deferred(loom::DeferredAnswer::from_host_token(token));
    } catch (...) {
    }
}

// Deliberate role authorship. As every outbound door: the payload is admitted host-side,
// then routed through the gated WeaveBus, which stamps the loaded weave's id from the
// connection and asks the Switchboard's authorship door to verify membership. An invalid
// result maps to the precise status, so a loaded weave learns "you do not hold that role".
static ZenStatus zen_host_role_send(void* ctx, const char* as_role, std::uint64_t target,
                                      std::uint64_t reply_to, std::uint64_t correlation,
                                      const std::uint8_t* payload, std::size_t len, std::uint64_t* attempt_out) {
    if (attempt_out != nullptr) { *attempt_out = 0; }
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        loom::Unverified u = loom::parse(loom::as_view(payload, len));
        std::shared_ptr<const loom::Schema> door =
            h->sb->resolve_schema(u.claimed_name(), u.claimed_version());
        if (!door) {
            return seam_reject(h, u, loom::WeaveId{target}, seam_unresolved());
        }
        if (room_spent(h, u, loom::WeaveId{target})) {
            return ZEN_ERR_PENDING_PER_SENDER;
        }
        loom::Admission a = loom::admit(u, door, h->sb->registry()); // the DLL-seam gate, host-side as always
        if (!a.ok()) {
            return seam_reject(h, u, loom::WeaveId{target}, seam_gate_refused(a));
        }
        const loom::Ticket t = h->gated->role_send(
            as_role, loom::WeaveId{target},
            loom::Message(std::move(a).value(), loom::WeaveId{}, loom::WeaveId{reply_to},
                          correlation));
        // Shape and schema failures returned above. An invalid ticket is authorship
        // refused, unless its reason is the waiting bound.
        if (attempt_out != nullptr) { *attempt_out = t.seq; }
        return send_status(t, ZEN_ERR_ROLE_AUTHORSHIP_DENIED);
    });
}

static ZenStatus zen_host_role_send_to_role(void* ctx, const char* as_role, const char* to_role,
                                              std::uint64_t reply_to, std::uint64_t correlation,
                                              const std::uint8_t* payload, std::size_t len, std::uint64_t* attempt_out) {
    if (attempt_out != nullptr) { *attempt_out = 0; }
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        loom::Unverified u = loom::parse(loom::as_view(payload, len));
        std::shared_ptr<const loom::Schema> door =
            h->sb->resolve_schema(u.claimed_name(), u.claimed_version());
        if (!door) {
            return seam_reject(h, u, loom::WeaveId{}, seam_unresolved(), to_role);
        }
        if (room_spent(h, u, loom::WeaveId{}, to_role)) {
            return ZEN_ERR_PENDING_PER_SENDER;
        }
        loom::Admission a = loom::admit(u, door, h->sb->registry());
        if (!a.ok()) {
            return seam_reject(h, u, loom::WeaveId{}, seam_gate_refused(a), to_role);
        }
        const loom::Ticket t = h->gated->role_send_to_role(
            as_role, to_role,
            loom::Message(std::move(a).value(), loom::WeaveId{}, loom::WeaveId{reply_to},
                          correlation));
        if (attempt_out != nullptr) { *attempt_out = t.seq; }
        return send_status(t, ZEN_ERR_ROLE_AUTHORSHIP_DENIED);
    });
}

// An ask, all four forms (ANS-08): admitted as a send is, then the ask door, which refuses a
// weave that cannot hear its ask end. NULL `to_role` is directed, NULL `as_role` personal.
static ZenStatus zen_host_ask(void* ctx, const char* as_role, std::uint64_t target,
                              const char* to_role, std::uint64_t reply_to,
                              std::uint64_t correlation, const std::uint8_t* payload,
                              std::size_t len, std::uint64_t* attempt_out) {
    if (attempt_out != nullptr) { *attempt_out = 0; }
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        const loom::WeaveId to = to_role == nullptr ? loom::WeaveId{target} : loom::WeaveId{};
        const char* role = to_role == nullptr ? "" : to_role;
        loom::Unverified u = loom::parse(loom::as_view(payload, len));
        std::shared_ptr<const loom::Schema> door =
            h->sb->resolve_schema(u.claimed_name(), u.claimed_version());
        if (!door) {
            return seam_reject(h, u, to, seam_unresolved(), role);
        }
        if (room_spent(h, u, to, role)) {
            return ZEN_ERR_PENDING_PER_SENDER;
        }
        loom::Admission a = loom::admit(u, door, h->sb->registry());
        if (!a.ok()) {
            return seam_reject(h, u, to, seam_gate_refused(a), role);
        }
        loom::Message msg(std::move(a).value(), loom::WeaveId{}, loom::WeaveId{reply_to},
                          correlation);
        loom::Bus& bus = *h->gated;
        const bool authored = as_role != nullptr;
        const loom::Ticket t =
            to_role == nullptr
                ? (authored ? bus.role_ask(as_role, to, std::move(msg)) : bus.ask(to, std::move(msg)))
                : (authored ? bus.role_ask_role(as_role, to_role, std::move(msg))
                            : bus.ask_role(to_role, std::move(msg)));
        if (attempt_out != nullptr) { *attempt_out = t.seq; }
        if (t.refusal == loom::RefusalReason::AskEndedNotAccepted) {
            return ZEN_ERR_ASK_ENDED_NOT_ACCEPTED;
        }
        return send_status(t, t.refusal == loom::RefusalReason::RoleAuthorshipDenied
                                  ? ZEN_ERR_ROLE_AUTHORSHIP_DENIED
                                  : ZEN_ERR_REFUSED);
    });
}

static ZenStatus zen_host_role_publish(void* ctx, const char* as_role, std::uint64_t reply_to,
                                         std::uint64_t correlation, const std::uint8_t* payload,
                                         std::size_t len, std::uint64_t* recipients_out) {
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        if (recipients_out != nullptr) {
            *recipients_out = 0;
        }
        loom::Unverified u = loom::parse(loom::as_view(payload, len));
        std::shared_ptr<const loom::Schema> door =
            h->sb->resolve_schema(u.claimed_name(), u.claimed_version());
        if (!door) {
            return kUnheardPublication; // a role publication is a publication
        }
        if (room_spent(h, u, loom::WeaveId{})) {
            return ZEN_ERR_PENDING_PER_SENDER;
        }
        loom::Admission a = loom::admit(u, door, h->sb->registry());
        if (!a.ok()) {
            return seam_reject(h, u, loom::WeaveId{}, seam_gate_refused(a));
        }
        const loom::RolePublication p = h->gated->role_publish(
            as_role, loom::Message(std::move(a).value(), loom::WeaveId{}, loom::WeaveId{reply_to},
                                   correlation));
        if (!p.authored) {
            return ZEN_ERR_ROLE_AUTHORSHIP_DENIED;
        }
        if (recipients_out != nullptr) {
            *recipients_out = p.recipients;
        }
        if (p.refusal == loom::RefusalReason::PendingPerSender) {
            return ZEN_ERR_PENDING_PER_SENDER;
        }
        return ZEN_OK;
    });
}

// ---- calls (MSG-14) --------------------------------------------------------
// The argument is admitted here at the shape it names, as an outbound payload is, then the gated
// WeaveBus's call door decides the rest: authority, the holder, the function, both gates. The
// answer crosses back as value bytes the library re-admits against its own output shape. A call
// the seam refuses before the door is told to the tap by the call unit, authority first.

static void say_words(ZenByteSink sink, const std::string& words) {
    if (sink.write != nullptr && !words.empty()) {
        sink.write(sink.ctx, reinterpret_cast<const std::uint8_t*>(words.data()), words.size());
    }
}

static ZenStatus call_status(loom::CallRefusal r) {
    return ZEN_ERR_CALL_BASE - static_cast<ZenStatus>(r);
}

static ZenStatus zen_host_call(void* ctx, const char* role, const std::uint8_t* argument,
                               std::size_t len, const char* output_name,
                               std::uint32_t output_version, ZenByteSink answer,
                               ZenByteSink words) {
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        const std::string_view to(role == nullptr ? "" : role);
        loom::Unverified u = loom::parse(loom::as_view(argument, len));
        std::shared_ptr<const loom::Schema> door =
            h->sb->resolve_schema(u.claimed_name(), u.claimed_version());
        std::shared_ptr<const loom::Schema> output =
            output_name == nullptr ? nullptr : h->sb->resolve_schema(output_name, output_version);
        auto refused = [&](loom::CallRefusal why, std::string said) {
            const loom::CallResult r = loom::CallDoor::refuse(
                *h->sb, h->self, to, u.claimed_name(), u.claimed_version(), why, std::move(said));
            say_words(words, r.words);
            return call_status(r.refusal);
        };
        if (!door || !output) {
            return refused(loom::CallRefusal::NotProvided,
                           "no function takes or answers a shape this host does not know");
        }
        loom::Admission a = loom::admit(u, door, h->sb->registry());
        if (!a.ok()) {
            return refused(loom::CallRefusal::ArgumentRefused, a.first_error().message());
        }
        const loom::CallResult r = h->gated->call(to, std::move(a).value(), output);
        say_words(words, r.words);
        if (r.refusal != loom::CallRefusal::None) {
            return call_status(r.refusal);
        }
        if (!r.answer) {
            return call_status(loom::CallRefusal::Failed); // an answer that did not come
        }
        const std::string bytes = loom::serialize(*r.answer);
        if (answer.write != nullptr) {
            answer.write(answer.ctx, reinterpret_cast<const std::uint8_t*>(bytes.data()),
                         bytes.size());
        }
        return ZEN_OK;
    });
}

// ---- Senses ----------------------------------------------------------------
//
// Same shape as every other outbound door: the value crosses as bytes, the HOST
// admits it through the one gate, and the host — not the library — knows which
// weave is speaking, whether it declared the shape, and whether it holds the
// role. A library requests; it never attests.

/// The four distinct Sense refusals, back to the seam's four distinct statuses.
static ZenStatus sense_status_of(loom::SenseRefusal why) {
    switch (why) {
    case loom::SenseRefusal::NoClaim:
        return ZEN_ERR_SENSE_NO_CLAIM;
    case loom::SenseRefusal::NotAuthorized:
        return ZEN_ERR_SENSE_NOT_AUTHORIZED;
    case loom::SenseRefusal::Undeclared:
        return ZEN_ERR_SENSE_UNDECLARED;
    case loom::SenseRefusal::RoleNotHeld:
        return ZEN_ERR_SENSE_ROLE_NOT_HELD;
    case loom::SenseRefusal::GateRefused:
    // a claim in another definition than the one this name and version resolves to here
    case loom::SenseRefusal::OtherDefinition:
        return ZEN_ERR_REFUSED;
    case loom::SenseRefusal::None:
        break;
    }
    return ZEN_OK;
}

/// Fill the C-layout authorship from the host's own reading, and write the authored role
/// name into the library's own sink, exactly, at whatever length it is (see ZenSenseBy: a
/// fixed buffer would truncate). A personal claim leaves the sink untouched, so "nothing
/// written" means "no role", which no real role name can imitate.
static void fill_sense_by(const loom::SenseReading& r, ZenByteSink role_sink, ZenSenseBy* by) {
    if (by != nullptr) {
        ZenSenseBy full{};
        full.author = r.by.author.value;
        full.author_life = r.by.author_life;
        full.author_incarnation = r.by.author_incarnation;
        full.author_life_is_current = r.by.author_life_is_current ? 1u : 0u;
        // Carried separately from the life fact on purpose: a same-life
        // replacement moves the incarnation and not the life, so deriving this
        // from the line above would report a predecessor's claim as the current
        // incarnation's.
        full.author_incarnation_is_current = r.by.author_incarnation_is_current ? 1u : 0u;
        full.role_holder_is_current = r.by.role_holder_is_current ? 1u : 0u;
        full.revision = r.by.revision;
        // As far as the library's own size reaches, and its size as it said it.
        full.size = by->size;
        std::memcpy(by, &full, std::min<std::size_t>(by->size, sizeof(ZenSenseBy)));
    }
    if (role_sink.write != nullptr && !r.by.role.empty()) {
        role_sink.write(role_sink.ctx,
                          reinterpret_cast<const std::uint8_t*>(r.by.role.data()),
                          r.by.role.size());
    }
}

static ZenStatus zen_host_sense_claim(void* ctx, const std::uint8_t* payload, std::size_t len,
                                      std::uint64_t* revision_out) {
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        loom::Unverified u = loom::parse(loom::as_view(payload, len));
        std::shared_ptr<const loom::Schema> door =
            h->sb->resolve_schema(u.claimed_name(), u.claimed_version());
        if (!door) {
            // A claim of a shape this Loom never heard of is a seam rejection like
            // any other, and is observable for the same reason (MSG-08).
            return seam_reject(h, u, loom::WeaveId{}, seam_unresolved());
        }
        loom::Admission a = loom::admit(u, door, h->sb->registry());
        if (!a.ok()) {
            return seam_reject(h, u, loom::WeaveId{}, seam_gate_refused(a));
        }
        const loom::SenseClaimResult r = h->gated->claim(std::move(a).value());
        if (revision_out != nullptr) {
            *revision_out = r.revision;
        }
        return r.accepted ? ZEN_OK : sense_status_of(r.why);
    });
}

static ZenStatus zen_host_sense_role_claim(void* ctx, const char* as_role,
                                             const std::uint8_t* payload, std::size_t len,
                                             std::uint64_t* revision_out) {
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        loom::Unverified u = loom::parse(loom::as_view(payload, len));
        std::shared_ptr<const loom::Schema> door =
            h->sb->resolve_schema(u.claimed_name(), u.claimed_version());
        if (!door) {
            return seam_reject(h, u, loom::WeaveId{}, seam_unresolved());
        }
        loom::Admission a = loom::admit(u, door, h->sb->registry());
        if (!a.ok()) {
            return seam_reject(h, u, loom::WeaveId{}, seam_gate_refused(a));
        }
        const loom::SenseClaimResult r =
            h->gated->role_claim(as_role != nullptr ? as_role : "", std::move(a).value());
        if (revision_out != nullptr) {
            *revision_out = r.revision;
        }
        return r.accepted ? ZEN_OK : sense_status_of(r.why);
    });
}

// A loaded claimant's joint offer. The bytes are admitted host-side exactly as a claim's
// are, then handed to the gated bus, which checks the operation, the exact claimant and the
// bound revision (docs/reference/joint-publication.md).
static ZenStatus zen_host_sense_offer(void* ctx, std::uint64_t op, const std::uint8_t* payload,
                                      std::size_t len) {
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        loom::Unverified u = loom::parse(loom::as_view(payload, len));
        std::shared_ptr<const loom::Schema> door =
            h->sb->resolve_schema(u.claimed_name(), u.claimed_version());
        if (!door) {
            return seam_reject(h, u, loom::WeaveId{}, seam_unresolved());
        }
        loom::Admission a = loom::admit(u, door, h->sb->registry());
        if (!a.ok()) {
            return seam_reject(h, u, loom::WeaveId{}, seam_gate_refused(a));
        }
        const loom::JointResult r = h->gated->offer_claim(op, std::move(a).value());
        if (r.ok) {
            return ZEN_OK;
        }
        return static_cast<ZenStatus>(ZEN_ERR_JOINT_BASE - static_cast<int>(r.why));
    });
}

static ZenStatus zen_host_sense_observe(void* ctx, std::uint64_t author, const char* shape_name,
                                        std::uint32_t shape_version, ZenByteSink sink,
                                        ZenByteSink role_sink, ZenSenseBy* by) {
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        // The host resolves the shape it was NAMED. A library asking for a shape this
        // Loom never registered is the same seam rejection as an emission of one, and
        // is observable for the same reason (MSG-08).
        std::shared_ptr<const loom::Schema> shape =
            h->sb->resolve_schema(shape_name != nullptr ? shape_name : "", shape_version);
        if (!shape) {
            return ZEN_ERR_UNKNOWN_SCHEMA;
        }
        const loom::SenseReading r = h->gated->observe(loom::WeaveId{author}, std::move(shape));
        if (!r) {
            return sense_status_of(r.refusal);
        }
        fill_sense_by(r, role_sink, by);
        // The value crosses as BYTES the library copies out of the sink — the same
        // ownership rule every other outbound value follows. No host pointer into
        // the repository ever reaches the library, so a loaded reader has exactly the
        // reach a native one has: none.
        const std::string bytes = loom::serialize(*r.value);
        sink.write(sink.ctx, reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
        return ZEN_OK;
    });
}

static ZenStatus zen_host_sense_observe_role(void* ctx, const char* role,
                                               const char* shape_name,
                                               std::uint32_t shape_version, ZenByteSink sink,
                                               ZenByteSink role_sink, ZenSenseBy* by) {
    return seam_guarded([&]() -> ZenStatus {
        auto* h = static_cast<HostCtx*>(ctx);
        std::shared_ptr<const loom::Schema> shape =
            h->sb->resolve_schema(shape_name != nullptr ? shape_name : "", shape_version);
        if (!shape) {
            return ZEN_ERR_UNKNOWN_SCHEMA;
        }
        const loom::SenseReading r =
            h->gated->observe_role(role != nullptr ? role : "", std::move(shape));
        if (!r) {
            return sense_status_of(r.refusal);
        }
        fill_sense_by(r, role_sink, by);
        const std::string bytes = loom::serialize(*r.value);
        sink.write(sink.ctx, reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
        return ZEN_OK;
    });
}

} // extern "C"

// ---- the host adapter: a Weave backed by a library instance ---------------

class HostAdapter final : public loom::Weave {
public:
    HostAdapter(const ZenWeaveAbi* abi, void* instance, std::shared_ptr<LoadedLibrary> lib,
                std::vector<std::shared_ptr<const Schema>> accepted,
                std::shared_ptr<const Schema> state_schema, loom::Switchboard* bus,
                std::vector<std::shared_ptr<const Schema>> claims = {},
                std::vector<std::shared_ptr<const Schema>> emits = {},
                std::vector<ProvidedShapes> provides = {})
        : abi_(abi), instance_(instance), lib_(std::move(lib)), accepted_(std::move(accepted)),
          claims_(std::move(claims)), emits_(std::move(emits)), provides_(std::move(provides)),
          state_schema_(std::move(state_schema)), bus_(bus) {}

    /// The one place a live dynamic artifact ends, whoever caused it: the Kernel unloading, a
    /// host dropping the adapter, or a prepared replacement discarding its candidate inside a
    /// delivery. The bus does not know a Kernel exists, so the notification lives here. The
    /// body destroys the instance and releases the artifact record; `lib_`, a member, is
    /// released afterwards, so the library cannot close before its instance is gone.
    ~HostAdapter() override {
        if (!keep_instance_) {
            destroy_instance(abi_, instance_);
        }
        if (owner_ != nullptr) {
            owner_->adapter_destroyed(artifact_, this);
        }
    }

    void set_self(loom::WeaveId id) { self_ = id; }
    /// The containment of the image this adapter runs now, which a reload changes.
    std::string containment() const { return lib_->containment(instance_); }
    const std::shared_ptr<const Schema>& state_schema() const { return state_schema_; }

    /// Bind this adapter to the Kernel record that names it, and to nothing
    /// otherwise: an adapter with no owner (one whose registration threw before a
    /// record existed) simply destroys its instance and goes.
    void attach(loom::Kernel* owner, std::string artifact) {
        owner_ = owner;
        artifact_ = std::move(artifact);
    }
    void detach() noexcept { owner_ = nullptr; }

    /// The instance it runs, for a Kernel that adopts it from this adapter's Kernel.
    void* instance() const noexcept { return instance_; }
    /// The instance stops being this adapter's to destroy: it is leaving for another Kernel's
    /// adapter, or this adapter is that one and is not yet registered, so a refused registration
    /// leaves the instance its giver's.
    void give_up() noexcept { keep_instance_ = true; }
    /// From here the instance is this adapter's to destroy (an adoption that has succeeded).
    void own_instance() noexcept { keep_instance_ = false; }

    // Swap the backing library in place (hot-reload), destroying the old
    // instance while the old library is still open — which the argument order
    // guarantees: `lib_` is not reassigned until after the destroy above it.
    void rebind(const ZenWeaveAbi* new_abi, void* new_instance,
                std::shared_ptr<LoadedLibrary> new_lib,
                std::vector<std::shared_ptr<const Schema>> new_claims,
                std::vector<std::shared_ptr<const Schema>> new_emits,
                std::vector<ProvidedShapes> new_provides) {
        destroy_instance(abi_, instance_);
        abi_ = new_abi;
        instance_ = new_instance;
        lib_ = std::move(new_lib);
        // The functions belong to the code too: a call after this reaches the successor's.
        provides_ = std::move(new_provides);
        // The successor's declared sets are its own. The accept-set was required equal
        // before this ran; the claim-set and emit-set may differ, and the bus reads both again
        // at `swap_state` (SENSE-04: the claim-set belongs to the code).
        claims_ = std::move(new_claims);
        emits_ = std::move(new_emits);
        // A successor reloaded over a predecessor that could not apply a published value is
        // shown it again (`Switchboard::swap_state`); every image the version gate admits
        // carries the `claim_published` slot (KERN-04).
    }

    /// The host's half of the showing: the published value crosses as bytes the library
    /// admits again against its own claim-set; no host table crosses, since this is not a
    /// delivery. The status is mapped as the slot's comment in zen/kernel/abi.h says: ZEN_OK
    /// is Applied, ZEN_CLAIM_DECLINED is Declined, every other status is Failed, recorded
    /// against this instance and publication. A descriptor with a NULL slot answers Failed
    /// too: a value a weave cannot be shown is a value it did not apply.
    loom::Weave::PublishedClaim claim_published(const loom::Value& value) override {
        using Answer = loom::Weave::PublishedClaim;
        if (abi_->claim_published == nullptr) {
            return Answer::Failed;
        }
        const std::string bytes = loom::serialize(value);
        const ZenStatus st = abi_->claim_published(
            instance_, reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
        if (st == ZEN_OK) {
            return Answer::Applied;
        }
        if (st == ZEN_CLAIM_DECLINED) {
            return Answer::Declined;
        }
        return Answer::Failed;
    }

    std::vector<std::shared_ptr<const Schema>> accepted_schemas() const override {
        return accepted_;
    }

    /// The declared claim-set the library published in its manifest, so a loaded artifact
    /// answers "what Senses can you provide?" as a native weave does, before it claims anything.
    std::vector<std::shared_ptr<const Schema>> claimed_schemas() const override {
        return claims_;
    }

    /// The declared emit-set the library published in its manifest, so the bus claims a
    /// loaded emitter's definitions beside its accept-set as it does a native weave's. What the
    /// artifact may send is still its grant's alone.
    std::vector<std::shared_ptr<const Schema>> emitted_schemas() const override {
        return emits_;
    }

    /// The functions the manifest says the image provides (MSG-14). Each runs the image's
    /// `provide` slot, handed the argument's bytes and no instance or table, with every host door
    /// shut for its length; the library and its descriptor are held for the run, never the
    /// instance.
    std::vector<loom::ProvidedFunction> provided_functions() const override {
        std::vector<loom::ProvidedFunction> out;
        out.reserve(provides_.size());
        for (const ProvidedShapes& f : provides_) {
            out.push_back(loom::ProvidedFunction{
                f.input, f.output,
                [lib = lib_, abi = abi_](const loom::Value& argument) -> loom::ProvidedAnswer {
                    HostBytes answer;
                    HostBytes words;
                    ZenStatus st = ZEN_ERR;
                    {
                        const FunctionRunning shut;
                        st = lib->provide(abi, loom::serialize(argument),
                                          ZenByteSink{&answer, &zen_host_sink},
                                          ZenByteSink{&words, &zen_host_sink});
                    }
                    if (st != ZEN_OK || answer.lost) {
                        std::string said = words.bytes;
                        if (said.empty()) {
                            said = answer.lost ? "the host could not hold the function's answer"
                                               : "the function failed with status " +
                                                     std::to_string(st);
                        }
                        return loom::ProvidedAnswer{std::nullopt, std::nullopt, std::move(said)};
                    }
                    return loom::ProvidedAnswer{std::nullopt, std::move(answer.bytes), {}};
                }});
        }
        return out;
    }

    void handle(const loom::Message& in, loom::Bus& bus) override {
        const std::string bytes = loom::serialize(in.payload);
        // `bus` is the per-delivery WeaveBus (it gates by this loaded Weave's id);
        // bus_ is the Switchboard, used only to resolve emitted schemas.
        HostCtx ctx{&bus, bus_, self_};
        // By name, in declaration order (KERN-04). send_to_role and role_publish share a
        // type (attempt_out and recipients_out are both uint64_t*), so a designator can still
        // name the wrong function; the loaded semantic witness tells destination, role
        // provenance and attempt from count through this table. The payload gate cannot.
        // See docs/reference/dynamic-abi.md#constructing-the-tables.
        ZenHostApi api{.size                 = sizeof(ZenHostApi),
                       .ctx                  = &ctx,
                       .send                 = &zen_host_send,
                       .publish              = &zen_host_publish,
                       .send_to_role         = &zen_host_send_to_role,
                       .defer_answer         = &zen_host_defer_answer,
                       .answer_deferred      = &zen_host_answer_deferred,
                       .release_deferred     = &zen_host_release_deferred,
                       .answer               = &zen_host_answer,
                       .role_send          = &zen_host_role_send,
                       .role_send_to_role  = &zen_host_role_send_to_role,
                       .role_publish       = &zen_host_role_publish,
                       .sense_claim          = &zen_host_sense_claim,
                       .sense_role_claim   = &zen_host_sense_role_claim,
                       .sense_observe        = &zen_host_sense_observe,
                       .sense_observe_role = &zen_host_sense_observe_role,
                       // the claimant's joint offer; its type is unique in this table
                       .sense_offer          = &zen_host_sense_offer,
                       // since 15; its type is unique too
                       .ask                  = &zen_host_ask,
                       // since 17, last in declaration order; its type is unique
                       .call                 = &zen_host_call};
        // Provenance crosses as host-computed facts beside the sender, and it
        // crosses ONE WAY ONLY: the role doors above carry REQUESTS the host
        // verifies, never attested facts, so the seam is a place a loaded weave
        // learns Loom's word and never a place it can invent one.
        std::uint32_t prov = ZEN_PROV_NONE;
        switch (in.provenance.kind()) {
        case Provenance::Kind::DispatchRefusal:
            prov = ZEN_PROV_DISPATCH_REFUSAL;
            break;
        case Provenance::Kind::AskEnded:
            prov = ZEN_PROV_ASK_ENDED;
            break;
        case loom::Provenance::Kind::Answer:
            prov = ZEN_PROV_ANSWER;
            break;
        case loom::Provenance::Kind::Activation:
            prov = ZEN_PROV_ACTIVATION;
            break;
        case loom::Provenance::Kind::None:
            break;
        }
        // The authored role: the delivery's stamped fact, NUL-terminated for the seam;
        // NULL means personal speech. The addressed role likewise; NULL for a directed send and
        // a publication.
        const std::string authored(in.provenance.authored_role());
        const ZenDelivery delivery{
            .size = sizeof(ZenDelivery),
            .provenance = prov,
            .sender = in.sender.value,
            .reply_to = in.reply_to.value,
            .correlation = in.correlation,
            .attested_sequence = in.provenance.attested_sequence(),
            .authored_role = authored.empty() ? nullptr : authored.c_str(),
            .addressed_role = in.addressed_role.empty() ? nullptr : in.addressed_role.c_str(),
            // The turn's time, when a wait began this turn: an image in this process reads the
            // clock as easily, so it is told whatever its grant (a box withholds it, wasm_box.cpp).
            .turn = in.turn ? std::uint32_t{ZEN_TURN_KNOWN} : 0u,
            .turn_ms = in.turn ? in.turn->ms : 0,
            .turn_date_ms = in.turn ? in.turn->date_ms : 0};
        // The library handler's status is contained, not discarded. The delivery was valid
        // and the library's error stays its own: nothing is refused, retried or translated,
        // and no weave can read the status. But `do_handle` catches every exception at the
        // seam and returns ZEN_ERR, so this is the one place that knows the handler did not
        // complete: the fact crosses back and the Switchboard says `HandlerFailed`, not
        // `Delivered`.
        const ZenStatus st =
            abi_->handle(instance_, &delivery, reinterpret_cast<const std::uint8_t*>(bytes.data()),
                         bytes.size(), &api);
        if (st != ZEN_OK && bus_ != nullptr) {
            bus_->note_handler_failure();
        }
    }

    loom::Value snapshot() const override {
        HostBytes out;
        ZenByteSink sink{&out, &zen_host_sink};
        const ZenStatus st = abi_->snapshot(instance_, sink);
        if (st != ZEN_OK) {
            throw DllBoundaryError("library snapshot() failed with status " + std::to_string(st));
        }
        return admit_bytes(held_bytes(out, "snapshot()"), state_schema_, "snapshot");
    }

    loom::Value policy() const override {
        HostBytes out;
        ZenByteSink sink{&out, &zen_host_sink};
        const ZenStatus st = abi_->policy(instance_, sink);
        if (st != ZEN_OK) {
            throw DllBoundaryError("library policy() failed with status " + std::to_string(st));
        }
        return admit_bytes(held_bytes(out, "policy()"), loom::lifecycle_policy_schema(), "policy");
    }

    void revive(const loom::Value& state) override {
        const std::string bytes = loom::serialize(state);
        const ZenStatus st = abi_->revive(
            instance_, reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
        if (st != ZEN_OK) {
            throw DllBoundaryError("library revive() failed with status " + std::to_string(st));
        }
    }

private:
    loom::Value admit_bytes(const std::string& bytes, const std::shared_ptr<const Schema>& door,
                           const char* what) const {
        loom::Unverified u = loom::parse(bytes);
        loom::Admission a = loom::admit(u, door, bus_->registry()); // the DLL-seam gate, host-side
        if (!a.ok()) {
            throw DllBoundaryError(std::string("library ") + what + " refused by the gate: " +
                                   a.first_error().message());
        }
        return std::move(a).value();
    }

    const ZenWeaveAbi* abi_;
    void* instance_;
    /// DECLARED AFTER `instance_` ON PURPOSE, and it is load-bearing: members are
    /// destroyed in reverse declaration order and after the destructor body, so
    /// this share of the library outlives both the body's destroy() call and the
    /// instance pointer it used.
    std::shared_ptr<LoadedLibrary> lib_;
    std::vector<std::shared_ptr<const Schema>> accepted_;
    std::vector<std::shared_ptr<const Schema>> claims_; ///< the declared claim-set
    std::vector<std::shared_ptr<const Schema>> emits_;  ///< the declared emit-set
    std::vector<ProvidedShapes> provides_;              ///< the functions it provides
    std::shared_ptr<const Schema> state_schema_;
    loom::Switchboard* bus_;
    loom::WeaveId self_{};
    /// The Kernel whose record names this adapter, and under which name. Null
    /// whenever no record does — before registration succeeds, and after a record
    /// is dropped by anything other than this destructor.
    loom::Kernel* owner_ = nullptr;
    std::string artifact_;
    /// The instance is someone else's to destroy: it left for another Kernel, or it is not yet
    /// registered here.
    bool keep_instance_ = false;
};

// ---- Kernel ----------------------------------------------------------------

const char* name_of(ArtifactStatus s) noexcept {
    switch (s) {
    case ArtifactStatus::NotLoaded:
        return "NotLoaded";
    case ArtifactStatus::Live:
        return "Live";
    case ArtifactStatus::Sealed:
        return "Sealed";
    case ArtifactStatus::Dead:
        return "Dead";
    case ArtifactStatus::Unregistered:
        return "Unregistered";
    }
    return "Unknown";
}

KernelLifetimeCounts kernel_lifetime_counts() noexcept {
    KernelLifetimeCounts counts = ledger();
#if defined(LOOM_ENABLE_WASM)
    const detail::BoxCounts box = detail::box_counts();
    counts.modules_compiled = box.modules_compiled;
    counts.stores_opened = box.stores_opened;
    counts.stores_closed = box.stores_closed;
#endif
    return counts;
}

bool let_go_of_modules() {
#if defined(LOOM_ENABLE_WASM)
    return detail::box_rest();
#else
    return true;
#endif
}

namespace {

/// The Kernels of this copy of Loom, by identity, and the one lock under which any Kernel's
/// open offers are read or changed, since a giver reserves an offer its maker holds. Never
/// destroyed, so a Kernel that outlives the static objects still finds it; and holding no memory
/// of its own once the last Kernel and release are gone, so an image that is closed with a Loom
/// inside leaves nothing behind.
struct Adoptions {
    std::mutex lock;
    std::vector<std::pair<std::uint64_t, Kernel*>> kernels;
    std::uint64_t next_identity = 1;
    std::uint64_t next_reservation = 1;
    /// The numbers of the offers of other copies of Loom that a release of this one holds. Their
    /// makers cannot be asked from here, so this copy keeps to one release an offer by itself.
    std::vector<std::string> held_elsewhere;

    Kernel* find(std::uint64_t identity) const {
        for (const auto& [id, kernel] : kernels) {
            if (id == identity) {
                return kernel;
            }
        }
        return nullptr;
    }
    /// False when a release holds it already.
    bool hold_elsewhere(const std::string& number) {
        if (std::find(held_elsewhere.begin(), held_elsewhere.end(), number) !=
            held_elsewhere.end()) {
            return false;
        }
        held_elsewhere.push_back(number);
        return true;
    }
    void free_elsewhere(const std::string& number) { drop(held_elsewhere, number); }
    void leave(std::uint64_t identity, Kernel* kernel) { drop(kernels, {identity, kernel}); }

private:
    template <class T>
    static void drop(std::vector<T>& from, const std::type_identity_t<T>& what) {
        from.erase(std::remove(from.begin(), from.end(), what), from.end());
        if (from.empty()) {
            std::vector<T>().swap(from);
        }
    }
};

Adoptions& adoptions() {
    alignas(Adoptions) static unsigned char room[sizeof(Adoptions)];
    static Adoptions* const all = new (room) Adoptions;
    return *all;
}

std::uint64_t join_adoptions(Kernel* kernel) {
    Adoptions& all = adoptions();
    const std::lock_guard<std::mutex> hold(all.lock);
    const std::uint64_t id = all.next_identity++;
    all.kernels.emplace_back(id, kernel);
    return id;
}

} // namespace

namespace detail {

/// What a release to another copy of Loom answers that copy's Kernel from: the release's own facts,
/// and the giver, found again each time. The door is this struct's first use and points back at it.
struct Crossing {
    ZenHandOver door{};
    std::uint64_t giver = 0;
    std::string name;
    std::string number;
    ReleaseKind kind = ReleaseKind::Move;
    ParticipantRef weave{};
    bool adopted = false;

    static std::shared_ptr<Crossing> of(std::uint64_t giver, const std::string& name,
                                        const std::string& number, ReleaseKind kind,
                                        const ParticipantRef& weave);

    /// The giver, when `offered` is the number of the offer this was released to and the giver may
    /// let the weave go now; null with the reason otherwise.
    Kernel* ready(const char* offered, std::string& why) const;
    ZenStatus open(const char* offered, ZenRunningWeave* running, std::string& release,
                   std::string& why) const;
    ZenStatus box(const char* offered, std::string& beside, std::string& memory,
                  std::string& why) const;
    ZenStatus take(const char* offered, std::uint64_t adopter, const std::string& adopter_loom,
                   const std::string& where, std::string& waiting, std::string& why);
};

} // namespace detail

const char* name_of(ReleaseKind kind) noexcept {
    switch (kind) {
    case ReleaseKind::Move:
        return "move";
    case ReleaseKind::Copy:
        return "copy";
    }
    return "?";
}

Released::Released(Released&& other) noexcept
    : name_(std::move(other.name_)), giver_(other.giver_), offer_(std::move(other.offer_)),
      kind_(other.kind_), weave_(other.weave_), reservation_(other.reservation_),
      crossing_(std::move(other.crossing_)) {
    other.reservation_ = 0;
    other.giver_ = 0;
}

Released& Released::operator=(Released&& other) noexcept {
    if (this != &other) {
        forget();
        name_ = std::move(other.name_);
        giver_ = other.giver_;
        offer_ = std::move(other.offer_);
        kind_ = other.kind_;
        weave_ = other.weave_;
        reservation_ = other.reservation_;
        crossing_ = std::move(other.crossing_);
        other.reservation_ = 0;
        other.giver_ = 0;
    }
    return *this;
}

Released::~Released() { forget(); }

void Released::forget() noexcept {
    if (reservation_ != 0) {
        // The offer is its maker's again, open for another release, if its maker is still here
        // and has not spent or withdrawn it.
        Adoptions& all = adoptions();
        const std::lock_guard<std::mutex> hold(all.lock);
        if (crossing_ && !crossing_->adopted) {
            all.free_elsewhere(offer_.number);
        }
        Kernel* const maker = crossing_ ? nullptr : all.find(offer_.kernel);
        if (maker != nullptr) {
            for (Kernel::OpenOffer& open : maker->offers_) {
                if (open.reserved_by == reservation_) {
                    open.reserved_by = 0;
                }
            }
        }
    }
    name_.clear();
    giver_ = 0;
    offer_ = AdoptionOffer{};
    weave_ = loom::ParticipantRef{};
    reservation_ = 0;
    crossing_.reset();
}

Kernel::Kernel(loom::Switchboard& bus)
    : bus_(bus), admit_(admit_nothing()), identity_(join_adoptions(this)) {}

Kernel::Kernel(loom::Switchboard& bus, AdmissionPolicy policy) : Kernel(bus) {
    admit_with(std::move(policy));
}

Kernel::~Kernel() {
    // Gone from the process's Kernels first, so a release to one of its offers, or one it made,
    // finds no Kernel to adopt or to give.
    {
        Adoptions& all = adoptions();
        const std::lock_guard<std::mutex> hold(all.lock);
        all.leave(identity_, this);
    }
    // The names are copied first because unloading one artifact can release
    // ANOTHER: taking a weave off the bus can invalidate a prepared replacement,
    // which discards its candidate, whose adapter's destructor reaps that
    // artifact's record here. A later `unload` of a name already reaped simply
    // finds nothing and answers false.
    std::vector<std::string> names;
    names.reserve(libs_.size());
    for (const auto& entry : libs_) {
        names.push_back(entry.first);
    }
    for (const std::string& n : names) {
        unload(n);
    }
}

void Kernel::adapter_destroyed(const std::string& name, const HostAdapter* who) noexcept {
    auto it = libs_.find(name);
    // THE NAMESAKE CHECK. An artifact name is reusable the moment its predecessor
    // is released, so "there is a record under this name" is not the same question
    // as "that record is mine". Identity, never the name alone.
    if (it == libs_.end() || it->second.adapter != who) {
        return;
    }
    // No detach(): `who` is mid-destruction, and its owner pointer dies with it.
    libs_.erase(it);
}

void Kernel::forget(const std::string& name) noexcept {
    auto it = libs_.find(name);
    if (it == libs_.end()) {
        return;
    }
    // The adapter may still be alive — a host that took ownership through
    // `unregister_weave` and kept it. Cut its link to a record that is going, so
    // its eventual destructor cannot reach a Kernel that no longer names it.
    if (it->second.adapter != nullptr) {
        it->second.adapter->detach();
    }
    libs_.erase(it);
}

const Kernel::Loaded* Kernel::record_for(loom::WeaveId id) const {
    if (!id.valid()) {
        return nullptr;
    }
    for (const auto& entry : libs_) {
        if (entry.second.id == id) {
            return &entry.second;
        }
    }
    return nullptr;
}

Kernel::Manifest Kernel::reconstruct(const ZenWeaveAbi* abi, void* instance) {
    HostBytes out;
    ZenByteSink sink{&out, &zen_host_sink};
    const ZenStatus st = abi->describe(instance, sink);
    if (st != ZEN_OK) {
        throw DllBoundaryError("library describe() failed with status " + std::to_string(st));
    }
    loom::Unverified u = loom::parse(held_bytes(out, "describe()"));
    // The manifest at the version it claims, among the ones this host reads; the descriptor's
    // version was judged before the image ran.
    const std::shared_ptr<const Schema> meta = manifest_schema(u.claimed_version());
    if (meta == nullptr) {
        throw DllBoundaryError("library manifest is zen.Manifest version " +
                               std::to_string(u.claimed_version()) +
                               ", which this host does not read");
    }
    loom::Admission a = loom::admit(u, meta); // the gate, for the schema descriptor
    if (!a.ok()) {
        throw DllBoundaryError("library manifest refused by the gate: " + a.first_error().message());
    }
    const loom::Value& manifest = a.value();

    Manifest result;
    // Everything this manifest publishes is claimed by `result`, and only by it (LIFE-08):
    // `reconstruct` keeps nothing, so a refused candidate's vocabulary goes with its Manifest.
    // Referenced components first: a library whose doors, state, claims or emits nest a
    // shape brings it, and meets the same wall, so a component that conflicts with a live
    // library's, or a manifest carrying two definitions of one component, is refused with
    // the shape named. A native weave meets the same rule on the bus, in `register_weave`.
    decode_referenced(manifest, registry_, result.schemas);
    std::vector<std::shared_ptr<const Schema>> vocabulary;
    for (const loom::Cell& c : manifest.get("accepted")->as_list()) {
        auto s = decode_schema(*c.as_message(), registry_);
        vocabulary.push_back(s);
        result.accepted.push_back(std::move(s));
    }
    result.state = decode_schema(*manifest.get("state")->as_message(), registry_);
    vocabulary.push_back(result.state);
    // The declared claim-set. Optional: a weave that claims nothing emits no section, which
    // is a declaration rather than an absence. Claimed through the same agreement wall, so a
    // Sense shape two libraries disagree about refuses the load as a message shape does.
    if (const loom::Cell* claims = manifest.get("claims")) {
        for (const loom::Cell& c : claims->as_list()) {
            auto s = decode_schema(*c.as_message(), registry_);
            vocabulary.push_back(s);
            result.claims.push_back(std::move(s));
        }
    }
    // The declared emit-set, optional and claimed through the same wall for the same reason:
    // a shape this artifact says it will send is a promise about somebody else's door, so its
    // definition is compared at load. It is carried to the adapter for registration and
    // discovery; no grant is read from it.
    if (const loom::Cell* emits = manifest.get("emits")) {
        for (const loom::Cell& c : emits->as_list()) {
            auto s = decode_schema(*c.as_message(), registry_);
            vocabulary.push_back(s);
            result.emits.push_back(std::move(s));
        }
    }
    // The functions it provides (MSG-14), each shape claimed through the same wall: a function's
    // input or output two images define differently refuses the load. The image must carry the
    // slot that runs them, and one input names one function.
    if (const loom::Cell* provides = manifest.get("provides")) {
        if (abi->provide == nullptr) {
            throw DllBoundaryError("library manifest names provided functions, and the image has "
                                   "no provide slot to run them");
        }
        for (const loom::Cell& c : provides->as_list()) {
            const loom::Value& one = *c.as_message();
            ProvidedShapes f{decode_schema(*one.get("input")->as_message(), registry_),
                             decode_schema(*one.get("output")->as_message(), registry_)};
            for (const ProvidedShapes& g : result.provides) {
                if (g.input->name() == f.input->name() &&
                    g.input->version() == f.input->version()) {
                    throw DllBoundaryError("library manifest names two functions from " +
                                           f.input->name() + " v" +
                                           std::to_string(f.input->version()));
                }
            }
            vocabulary.push_back(f.input);
            vocabulary.push_back(f.output);
            result.provides.push_back(std::move(f));
        }
    }
    // The ask, if the artifact emitted one. READ AND CARRIED, NEVER CONSULTED: it
    // travels to the admission policy so a host can show a person what it was asked
    // for, and no line anywhere derives a grant from it (admission.hpp). It comes
    // through the same gate as every other section, so a malformed one is a refused
    // load rather than a surprise later.
    if (const loom::Cell* requests = manifest.get("requests")) {
        result.declared = decode_capability_ask(*requests->as_message());
        result.declared_present = true;
    }
    // One transaction, one publication: a disagreement about the last door leaves none of the
    // earlier ones claimed. The `referenced` chain above is claimed one entry at a time, since
    // each resolves against the ones before it; `result` releases it all the same.
    registry_.claim(result.schemas, vocabulary);
    return result;
}

void Kernel::admit_with(AdmissionPolicy policy) {
    // An empty std::function is not "no opinion", it is a crash waiting for the next
    // load. Clearing the policy means going back to deciding nothing, which is
    // refusing — never to anything permissive.
    admit_ = policy ? std::move(policy) : admit_nothing();
}

bool Kernel::ask_admission(AdmissionStage stage, AdmissionKind kind, const std::string& name,
                           const std::string& path, const std::vector<std::string>& roles,
                           const BuildIdentity& build, const CapabilityAsk* declared,
                           Grant* granted, std::string* why) const {
    AdmissionRequest req;
    req.stage = stage;
    req.kind = kind;
    req.name = name;
    req.path = path;
    req.roles = roles;
    req.build = build; // a copy SHARES the one reading; it does not start another
    if (declared != nullptr) {
        req.declared = *declared;
        req.declared_present = true;
    }
    AdmissionVerdict v = admit_(req);
    if (!v.admitted) {
        // The stage is named in the refusal because the two mean very different
        // things to whoever reads it: refused at `open` means no code from that file
        // ran, refused at `speak` means it ran and was then not allowed to say
        // anything. A weaver triaging a refusal needs to know which.
        *why = std::string("admission refused at ") + name_of(stage) + ": " + v.reason;
        return false;
    }
    if (stage == AdmissionStage::Speak && kind != AdmissionKind::Reload) {
        *granted = std::move(v.grant);
    }
    return true;
}

namespace {
std::vector<std::string> set_of(const std::string& role) {
    return role.empty() ? std::vector<std::string>{} : std::vector<std::string>{role};
}
} // namespace

LoadResult Kernel::load(const std::string& name, const std::string& path,
                        const std::string& role) {
    return load_impl(name, path, set_of(role), AdmissionKind::Load, nullptr, Creation{});
}

LoadResult Kernel::load(const std::string& name, const std::string& path,
                        const std::vector<std::string>& roles) {
    return load_impl(name, path, roles, AdmissionKind::Load, nullptr, Creation{});
}

LoadResult Kernel::load(const std::string& name, const std::string& path, const std::string& role,
                        Grant grant) {
    return load_impl(name, path, set_of(role), AdmissionKind::Load, &grant, Creation{});
}

LoadResult Kernel::load(const std::string& name, const std::string& path,
                        const std::vector<std::string>& roles, Grant grant) {
    return load_impl(name, path, roles, AdmissionKind::Load, &grant, Creation{});
}

LoadResult Kernel::load(const std::string& name, const std::string& path,
                        const std::vector<std::string>& roles, const Creation& creation) {
    return load_impl(name, path, roles, AdmissionKind::Load, nullptr, creation);
}

LoadResult Kernel::load(const std::string& name, const std::string& path,
                        const std::vector<std::string>& roles, const Creation& creation,
                        Grant grant) {
    return load_impl(name, path, roles, AdmissionKind::Load, &grant, creation);
}

std::optional<Value> Kernel::made_with(const std::string& name) const {
    auto it = libs_.find(name);
    return it == libs_.end() ? std::nullopt : it->second.made_with;
}

LoadResult Kernel::load_impl(const std::string& name, const std::string& path,
                             const std::vector<std::string>& roles, AdmissionKind kind,
                             const Grant* explicit_grant, const Creation& creation) {
    if (libs_.count(name) != 0) {
        return {false, {}, "already loaded: " + name};
    }
    // The first question, asked before the file is opened: `open_library` runs the image's
    // static initializers, so refusing here is the only containment an in-process kernel has
    // (admission.hpp). A host that named the grant at its call site has already decided.
    // Which build this is, only if the policy asks: `build` hashes the file on the first
    // question, so a policy deciding without the bytes costs nothing. One identity for this
    // whole operation, shared by both questions below; the next operation makes its own.
    Grant grant = (explicit_grant != nullptr) ? *explicit_grant : Grant{};
    const BuildIdentity build(path);
    if (explicit_grant == nullptr) {
        std::string why;
        if (!ask_admission(AdmissionStage::Open, kind, name, path, roles, build,
                           /*declared=*/nullptr, &grant, &why)) {
            return {false, {}, why};
        }
    }
    std::string error;
    // OWNED FROM THE FIRST MOMENT IT IS OPEN. Every refusal below simply returns:
    // the handle closes when this local share goes out of scope, so there is no
    // failure path that can forget to close and none that can close twice.
    std::shared_ptr<LoadedLibrary> lib = open_library(path, error);
    if (!lib) {
        return {false, {}, "open failed: " + error};
    }
    const ZenWeaveAbi* abi = lib->abi(error);
    if (abi == nullptr) {
        return {false, {}, error};
    }
    MakingWords words;
    std::optional<Value> made;
    void* instance = make_instance(*lib, abi, creation, words, made, error);
    if (instance == nullptr) {
        return {false, {}, error.empty() ? making_refused(words) : error};
    }

    std::unique_ptr<HostAdapter> adapter;
    bool adapter_built = false;
    try {
        Manifest mf = reconstruct(abi, instance);
        // The second question: what may it say? The manifest has crossed the gate, so the
        // declared ask can be shown to the policy as advice, never authority (admission.hpp).
        // The verdict's grant becomes the baseline, which GATE-05 freezes for this weave's
        // life. A refusal throws into the catch below, the path a bad manifest or a held role
        // takes, so the instance is destroyed and the library closed by the same machinery.
        if (explicit_grant == nullptr) {
            std::string why;
            if (!ask_admission(AdmissionStage::Speak, kind, name, path, roles, build,
                               mf.declared_present ? &mf.declared : nullptr, &grant, &why)) {
                throw DllBoundaryError(why);
            }
        }
        // What the grant asks of the image itself, before anything is registered: a box refuses
        // here, in words, a grant it cannot carry.
        {
            std::string why;
            if (!lib->mount(instance, grant, why)) {
                throw DllBoundaryError(why);
            }
        }
        // The baseline is kept with the record, for the image a reload brings in (GATE-05).
        Grant baseline = grant;
        adapter = std::make_unique<HostAdapter>(abi, instance, lib, std::move(mf.accepted),
                                                std::move(mf.state), &bus_, std::move(mf.claims),
                                                std::move(mf.emits), std::move(mf.provides));
        adapter_built = true;
        HostAdapter* raw = adapter.get();
        // A loaded library shares this address space and can reach syscalls directly, so its
        // bus grant bounds what it may say, never what it may touch; containment is the
        // out-of-process OS sandbox. docs/reference/capabilities.md#the-grant-in-process
        // docs/guides/dynamic-weaves.md#what-loading-it-in-process-means
        // The roles bind here, all or none (MSG-13): a refused set throws, binding none.
        loom::WeaveId id = bus_.register_weave(std::move(adapter), std::move(grant), roles);
        raw->set_self(id);
        // The manifest's claim becomes the record's: from here the artifact being
        // loaded is why its vocabulary resolves in this Kernel. Had anything above
        // thrown — a bad manifest, a held role, a schema disagreement — `mf` would
        // have died on the way out with the claim still in it.
        libs_.emplace(name, Loaded{name, std::move(lib), abi, raw, id, std::move(mf.schemas),
                                   std::move(baseline), std::move(made), path});
        // THE RECORD AND THE ADAPTER ARE NOW ONE THING. From here the adapter's
        // destructor releases this record, whoever destroys it — which is the
        // whole synchronization mechanism, and it is wired last so that a failed
        // registration leaves an adapter that reaps nothing.
        raw->attach(this, name);
        return {true, id, ""};
    } catch (const std::exception& e) {
        if (!adapter_built) {
            destroy_instance(abi, instance); // instance never reached an adapter
        } else if (adapter) {
            adapter.reset(); // built but not handed to the bus; dtor destroys the instance
        }
        // else: handed to the bus and register threw -> the moved adapter's dtor
        //       already destroyed the instance. Either way it was never attached,
        //       so nothing tried to reap a record that does not exist.
        return {false, {}, std::string("load refused: ") + e.what()};
    }
}

LoadResult Kernel::load_candidate(const std::string& name, const std::string& path,
                                  loom::WeaveId coordinator) {
    return candidate_impl(name, path, coordinator, nullptr, Creation{});
}

LoadResult Kernel::load_candidate(const std::string& name, const std::string& path,
                                  loom::WeaveId coordinator, Grant grant) {
    return candidate_impl(name, path, coordinator, &grant, Creation{});
}

LoadResult Kernel::load_candidate(const std::string& name, const std::string& path,
                                  loom::WeaveId coordinator, const Creation& creation) {
    return candidate_impl(name, path, coordinator, nullptr, creation);
}

LoadResult Kernel::candidate_impl(const std::string& name, const std::string& path,
                                  loom::WeaveId coordinator, const Grant* explicit_grant,
                                  const Creation& creation) {
    // The ordinary load, then the seal, rather than a second loading path that would drift:
    // the prepared artifact must be the one that becomes live. Nothing can observe the gap:
    // `fanout` chooses its recipients at enqueue, so a queued publication never named this
    // weave and a later one finds it sealed, and no delivery runs here, in host code.
    LoadResult lr =
        load_impl(name, path, /*roles=*/{}, AdmissionKind::Candidate, explicit_grant, creation);
    if (!lr.ok) {
        return lr;
    }
    if (!bus_.seal_weave(lr.id, coordinator)) {
        (void)unload(name); // could not be sealed => must not be left in the world
        return {false, {}, "candidate could not be sealed"};
    }
    return lr;
}

bool Kernel::commit_candidate(const std::string& incumbent_name,
                              const std::string& candidate_name, const std::string& role) {
    auto inc = libs_.find(incumbent_name);
    auto cand = libs_.find(candidate_name);
    if (inc == libs_.end() || cand == libs_.end()) {
        return false;
    }
    // The bus is the authority on who holds the role (KERN-03), and it is
    // the ONLY one: there is no kernel-side role to catch up afterwards, so this
    // is the whole operation. A commit through any other door — a prepared
    // replacement, or a direct `admit_candidate` this Kernel never hears about —
    // therefore leaves the Kernel's answers just as true as this one does.
    return bus_.commit_candidate(cand->second.id, inc->second.id, role);
}

ReloadResult Kernel::reload_from(const std::string& name, const std::string& new_path) {
    auto it = libs_.find(name);
    if (it == libs_.end()) {
        return {false, false, false, "not loaded: " + name};
    }
    Loaded& rec = it->second;

    // The new bytes are put to the policy before they are opened: the host approved a build,
    // and this is another. A policy cannot grant again: a reload keeps the WeaveId and its
    // baseline (GATE-05), so `ask_admission` drops the verdict's grant for `Reload`, and a
    // policy that wants different authority refuses. The new bytes are identified only if
    // the policy asks, once, never from the incumbent's identity (see `load_impl`).
    const BuildIdentity new_build(new_path);
    {
        Grant ignored;
        std::string why;
        if (!ask_admission(AdmissionStage::Open, AdmissionKind::Reload, name, new_path,
                           /*roles=*/{}, new_build, /*declared=*/nullptr, &ignored,
                           &why)) {
            return {false, false, false, why};
        }
    }

    std::string error;
    // The candidate is judged before the incumbent is touched: its ABI version (KERN-04),
    // descriptor and manifest are all checked before the incumbent's snapshot is taken, so a
    // refused replacement runs no code of the incumbent's and leaves it as it was. Owned from
    // the moment it is open, as in `load`: the handle closes when this share leaves scope.
    std::shared_ptr<LoadedLibrary> new_lib = open_library(new_path, error);
    if (!new_lib) {
        return {false, false, false, "open failed: " + error};
    }
    const ZenWeaveAbi* new_abi = new_lib->abi(error);
    if (new_abi == nullptr) {
        return {false, false, false, error};
    }
    // The new image is made with the value the load named: a reload is the same participant
    // in new code, so what it was made with does not change.
    MakingWords words;
    std::optional<Value> remade;
    const Creation kept = rec.made_with ? Creation::of(*rec.made_with) : Creation{};
    void* new_inst = make_instance(*new_lib, new_abi, kept, words, remade, error);
    if (new_inst == nullptr) {
        return {false, false, false, error.empty() ? making_refused(words) : error};
    }

    // Reconstruct the candidate's WHOLE manifest once: both halves of the
    // contract are checked from it, and neither check may commit anything.
    Manifest cand;
    try {
        cand = reconstruct(new_abi, new_inst);
    } catch (const std::exception& e) {
        destroy_instance(new_abi, new_inst);
        return {false, false, false, std::string("new library refused: ") + e.what()};
    }

    // The changed request. The bytes were approved above; the rebuilt artifact may now ask
    // for something the approved one did not. Asked at `Speak` so a policy sees the new
    // declaration, and still before the incumbent is touched.
    {
        Grant ignored;
        std::string why;
        if (!ask_admission(AdmissionStage::Speak, AdmissionKind::Reload, name, new_path,
                           /*roles=*/{}, new_build,
                           cand.declared_present ? &cand.declared : nullptr, &ignored, &why)) {
            destroy_instance(new_abi, new_inst);
            return {false, false, false, why};
        }
    }

    // The candidate's whole vocabulary against the bus's live one, before the incumbent is
    // touched. `reconstruct` checked it against this Kernel's decoding registry, but a
    // definition only a native weave holds lives only in the Switchboard's registry, which
    // `swap_state` claims into after the rebind, when a refusal would be too late. Asked here,
    // read-only; nothing runs before the swap, so this answer is the answer the claim gets.
    {
        std::vector<std::shared_ptr<const Schema>> closure;
        auto declare = [&closure](const std::shared_ptr<const Schema>& s) {
            collect_referenced(*s, closure);
            closure.push_back(s);
        };
        for (const auto& s : cand.accepted) {
            declare(s);
        }
        for (const auto& s : cand.claims) {
            declare(s);
        }
        for (const auto& s : cand.emits) {
            declare(s);
        }
        for (const ProvidedShapes& f : cand.provides) {
            declare(f.input);
            declare(f.output);
        }
        declare(cand.state);
        for (const auto& s : closure) {
            const std::shared_ptr<const Schema> live = bus_.resolve_schema(s->name(), s->version());
            if (live && !same_identity(*live, *s)) {
                destroy_instance(new_abi, new_inst);
                return {false, false, false,
                        std::string("new library refused: ") +
                            loom::SchemaConflict(s->name(), s->version(), live->content_id(),
                                                 s->content_id())
                                .what()};
            }
        }
    }

    const std::shared_ptr<const Schema>& old_state = rec.adapter->state_schema();
    if (!same_identity(*cand.state, *old_state)) {
        destroy_instance(new_abi, new_inst);
        return {true, false, true, "state schema version mismatch; reload refused"};
    }

    // The second half of the contract: the doors, against what the bus published for the
    // incumbent, the list delivery matches and a commit keeps, so equality makes the
    // retained set true. Refused before rebind, with the incumbent untouched, and without
    // residue (LIFE-08): `cand`'s claim is the only reason its schemas resolve, so returning
    // destroys it and a rejected candidate's own keys are no longer discoverable.
    if (!same_accepted_contract(cand.accepted, bus_.accepted_schemas(rec.id))) {
        destroy_instance(new_abi, new_inst);
        return {true, false, false, "accepted schema contract mismatch; reload refused"};
    }

    // The new image under the incumbent's baseline grant, which the reload keeps: a box that
    // cannot carry it refuses here, with the incumbent untouched.
    {
        std::string why;
        if (!new_lib->mount(new_inst, rec.grant, why)) {
            destroy_instance(new_abi, new_inst);
            return {false, false, false, "new library refused: " + why};
        }
    }

    std::string snapshot;
    try {
        // The reload's read, taken once the candidate is admitted: the live weave is shown
        // any publication it has not seen, as an ordinary snapshot shows it, but a weave held
        // behind a value it could not apply is not refused, since a reload is its repair; the
        // successor is shown the value again (docs/reference/joint-publication.md#repair).
        snapshot = bus_.snapshot_bytes(rec.id, loom::Switchboard::SnapshotAccess::Reload);
    } catch (const std::exception& e) {
        destroy_instance(new_abi, new_inst);
        return {false, false, false, std::string("snapshot of the live weave failed: ") + e.what()};
    }

    // Commit: swap the library behind the same adapter/WeaveId. rebind destroys
    // the old instance while the old library is still open — this local share is
    // what keeps it so, and dropping it at the end of the function is the close.
    // From here the incumbent is gone: a revive failure below leaves the weave
    // unavailable rather than rolling back (the honest edge named in the header).
    const std::shared_ptr<LoadedLibrary> old_lib = rec.lib;
    const loom::WeaveId id = rec.id;
    rec.adapter->rebind(new_abi, new_inst, new_lib, std::move(cand.claims), std::move(cand.emits),
                        std::move(cand.provides));
    rec.abi = new_abi;
    rec.lib = new_lib;
    rec.path = new_path;
    // The claim crosses with the code, without a gap (LIFE-08): the candidate's claim was
    // taken by `reconstruct`, and assigning it here releases the incumbent's afterwards, so a
    // shape the two share never falls to zero. Done before `swap_state`, which may destroy
    // `rec`.
    rec.schemas = std::move(cand.schemas);

    // Revive the new instance from the host-owned snapshot through the unbudgeted swap_state
    // path: a deliberate reload must never be blocked by, or draw down, the crash-revival
    // allowance. `rec` may not survive it: if a prepared replacement bound this weave as its
    // candidate, the swap ends that transaction, which discards the candidate and runs this
    // adapter's destructor, releasing the record. The two facts needed were copied above.
    loom::ReviveOutcome ro = bus_.swap_state(id, snapshot);

    if (libs_.count(name) == 0) {
        // The swap happened and was then undone by the discard. Saying `reloaded`
        // here would name a success whose subject no longer exists.
        return {true, false, false,
                "the reload ended a prepared replacement that had bound this weave as its "
                "candidate; the candidate was discarded and the artifact released"};
    }
    if (!ro.revived) {
        return {true, false, false, "revive after swap was refused"};
    }
    return {true, true, false, ""};
}

std::string Kernel::containment(const std::string& name) const {
    const auto it = libs_.find(name);
    if (it == libs_.end() || it->second.adapter == nullptr) {
        return "not loaded";
    }
    return it->second.adapter->containment();
}

bool Kernel::unload(const std::string& name) {
    auto it = libs_.find(name);
    if (it == libs_.end()) {
        return false; // including an artifact a transaction already discarded
    }
    // The name must be ours, not a reference into the record being destroyed: `unload_role`
    // passes a record's own `name`, and the adapter's destructor below erases that record,
    // so `forget()` would read freed memory. Copy first.
    const std::string artifact = name;
    const loom::WeaveId id = it->second.id;

    // Take the weave off the bus and destroy the adapter it hands back. That
    // destructor destroys the library instance and releases this artifact's
    // record — so by the time it returns, `it` is dangling and the record is
    // usually already gone. Nothing here dereferences it again.
    std::unique_ptr<loom::Weave> adapter = bus_.unregister_weave(id);
    adapter.reset();

    // Two cases leave the record standing: the bus never had this weave (a
    // transaction discarded it earlier and something still held the name), or the
    // bus handed the adapter to somebody else who is keeping it. Dropping our
    // share is correct for both — and in the second it deliberately does NOT
    // close the library, because a live adapter still holds one.
    forget(artifact);
    return true;
}

Kernel::OpenOffer* Kernel::open_offer(std::vector<OpenOffer>& offers, const std::string& number) {
    OpenOffer* found = nullptr;
    for (OpenOffer& open : offers) {
        if (host::constant_time_equal(open.number, number)) {
            found = &open;
        }
    }
    return found;
}

namespace {
std::string kernel_named(std::uint64_t identity) { return "Kernel " + std::to_string(identity); }

/// Which offer a door between two copies of Loom is for, told without the offer's number.
std::string digest_of(std::string_view number) { return detail::sha256_hex_prefix(number, 32); }

constexpr std::string_view kOfferText = "loom-adoption-offer:1:";
} // namespace

std::string_view Kernel::loom_mark() noexcept {
    // It names a copy and guards nothing: with no random source it is empty, and so is every
    // offer. Characters and no string, for what `Adoptions` says of an image that is closed.
    static const std::array<char, 16> mark = [] {
        std::array<char, 16> out{};
        const std::string from = host::secure_random_hex(out.size() / 2);
        std::copy_n(from.begin(), (std::min)(from.size(), out.size()), out.begin());
        return out;
    }();
    return mark[0] == '\0' ? std::string_view() : std::string_view(mark.data(), mark.size());
}

std::string AdoptionOffer::text() const {
    if (!valid()) {
        return {};
    }
    return std::string(kOfferText) + (loom.empty() ? std::string(Kernel::loom_mark()) : loom) +
           ":" + std::to_string(kernel) + ":" + number;
}

AdoptionOffer AdoptionOffer::from_text(std::string_view text) {
    const auto hex = [](std::string_view s, std::size_t digits) {
        return s.size() == digits && s.find_first_not_of("0123456789abcdef") == s.npos;
    };
    if (text.substr(0, kOfferText.size()) != kOfferText) {
        return {};
    }
    text.remove_prefix(kOfferText.size());
    const std::size_t first = text.find(':');
    const std::size_t last = text.rfind(':');
    if (first == text.npos || last == first) {
        return {};
    }
    AdoptionOffer out;
    const std::string_view id = text.substr(first + 1, last - first - 1);
    const auto read = std::from_chars(id.data(), id.data() + id.size(), out.kernel);
    if (read.ec != std::errc{} || read.ptr != id.data() + id.size() || out.kernel == 0 ||
        !hex(text.substr(0, first), 16) || !hex(text.substr(last + 1), 32)) {
        return {};
    }
    out.loom = text.substr(0, first);
    out.number = text.substr(last + 1);
    return out;
}

AdoptionOffer Kernel::offer_adoption() {
    // 16 bytes: a number no other Kernel, and no guess, will name while the offer is open.
    std::string number = host::secure_random_hex(16);
    if (number.empty()) {
        return {};
    }
    const std::lock_guard<std::mutex> hold(adoptions().lock);
    if (offers_.size() >= kMaxOpenOffers) {
        return {};
    }
    offers_.push_back(OpenOffer{number, 0});
    return AdoptionOffer{identity_, std::move(number), std::string(loom_mark())};
}

bool Kernel::withdraw_offer(const AdoptionOffer& offer) {
    if (offer.kernel != identity_ || offer.number.empty() ||
        (!offer.loom.empty() && offer.loom != loom_mark())) {
        return false;
    }
    const std::lock_guard<std::mutex> hold(adoptions().lock);
    OpenOffer* open = open_offer(offers_, offer.number);
    if (open == nullptr) {
        return false;
    }
    offers_.erase(offers_.begin() + (open - offers_.data()));
    return true;
}

bool Kernel::release(const std::string& name, const AdoptionOffer& offer, Released* out,
                     std::string* why) {
    return release_as(ReleaseKind::Move, name, offer, out, why);
}

bool Kernel::copy(const std::string& name, const AdoptionOffer& offer, Released* out,
                  std::string* why) {
    return release_as(ReleaseKind::Copy, name, offer, out, why);
}

bool Kernel::release_as(ReleaseKind kind, const std::string& name, const AdoptionOffer& offer,
                        Released* out, std::string* why) {
    std::string unread;
    std::string& said = why != nullptr ? *why : unread;
    if (out == nullptr) {
        said = "no release was asked for: `out` is null";
        return false;
    }
    // Between turns only: a weave whose handler is running, or that a delivery is about to
    // reach, is not its own to give, and nothing may leave a bus from under its callback.
    if (WeaveTransfer::dispatching(bus_)) {
        said = "this Kernel's bus is dispatching: '" + name + "' is released between turns";
        return false;
    }
    auto it = libs_.find(name);
    if (it == libs_.end()) {
        said = "not loaded: " + name;
        return false;
    }
    const ArtifactStatus now = status(name);
    if (now != ArtifactStatus::Live || it->second.path.empty() || it->second.adapter == nullptr) {
        said = "'" + name + "' is not a live weave this Kernel can give: it is " + name_of(now);
        return false;
    }
    const bool elsewhere = !offer.loom.empty() && offer.loom != loom_mark();
    if (elsewhere && !offer.valid()) {
        said = "the offer is empty";
        return false;
    }
    if (!elsewhere && offer.kernel == identity_) {
        said = "the offer is this Kernel's own: a weave is released to another Kernel";
        return false;
    }
    Released made;
    if (elsewhere) {
        Adoptions& all = adoptions();
        const std::lock_guard<std::mutex> hold(all.lock);
        if (!all.hold_elsewhere(offer.number)) {
            said = "a weave is already released to that offer of " + kernel_named(offer.kernel) +
                   " of another copy of Loom";
            return false;
        }
        made.reservation_ = all.next_reservation++;
    } else {
        Adoptions& all = adoptions();
        const std::lock_guard<std::mutex> hold(all.lock);
        Kernel* const maker = all.find(offer.kernel);
        if (maker == nullptr) {
            said = "no Kernel in this process made the offer: " + kernel_named(offer.kernel) +
                   " is not here";
            return false;
        }
        OpenOffer* open = open_offer(maker->offers_, offer.number);
        if (open == nullptr) {
            said = "the offer is not open on " + kernel_named(offer.kernel) +
                   ": it never made that number, or the offer was withdrawn or spent";
            return false;
        }
        if (open->reserved_by != 0) {
            said = "a weave is already released to that offer of " + kernel_named(offer.kernel);
            return false;
        }
        open->reserved_by = all.next_reservation++;
        made.reservation_ = open->reserved_by;
    }
    made.name_ = name;
    made.giver_ = identity_;
    made.offer_ = offer;
    made.kind_ = kind;
    made.weave_ = bus_.participant(it->second.id);
    if (elsewhere) {
        made.crossing_ = detail::Crossing::of(identity_, name, offer.number, kind, made.weave_);
    }
    *out = std::move(made); // a release `out` held before frees its own offer
    return true;
}

LoadResult Kernel::adopt(Released&& released) {
    if (!released.valid()) {
        return {false, {}, "nothing to adopt: the release is empty (moved from, already "
                           "adopted, or never made)"};
    }
    const std::string name = released.name_;
    if (released.crossing_) {
        return {false, {}, "'" + name + "' is released to an offer of another copy of Loom, not to " +
                               kernel_named(identity_)};
    }
    if (released.offer_.kernel != identity_) {
        return {false, {}, "'" + name + "' is released to an offer of " +
                               kernel_named(released.offer_.kernel) + ", not to " +
                               kernel_named(identity_)};
    }
    if (WeaveTransfer::dispatching(bus_)) {
        return {false, {}, "this Kernel's bus is dispatching: '" + name +
                               "' is adopted between turns"};
    }
    Kernel* giver = nullptr;
    {
        Adoptions& all = adoptions();
        const std::lock_guard<std::mutex> hold(all.lock);
        OpenOffer* open = open_offer(offers_, released.offer_.number);
        if (open == nullptr || open->reserved_by != released.reservation_) {
            return {false, {}, "the offer '" + name + "' was released to is not open here: it "
                                   "was spent or withdrawn"};
        }
        giver = all.find(released.giver_);
        if (giver == nullptr) {
            return {false, {}, "the Kernel that released '" + name + "', " +
                                   kernel_named(released.giver_) + ", is gone"};
        }
    }
    if (&giver->bus_ == &bus_) {
        return {false, {}, "'" + name + "' is on this Kernel's own bus: a weave is adopted from "
                               "another bus"};
    }
    if (WeaveTransfer::dispatching(giver->bus_)) {
        return {false, {}, "the giver's bus is dispatching: '" + name +
                               "' is adopted between turns"};
    }
    auto it = giver->libs_.find(name);
    if (it == giver->libs_.end() || giver->status(name) != ArtifactStatus::Live ||
        giver->bus_.participant(it->second.id) != released.weave_) {
        return {false, {}, kernel_named(released.giver_) + " no longer runs the weave it "
                               "released as '" + name + "'"};
    }
    if (libs_.count(name) != 0) {
        return {false, {}, "already loaded: " + name};
    }
    const std::vector<std::string> roles = giver->bus_.roles_of(it->second.id);
    for (const std::string& role : roles) {
        if (bus_.role_holder(role).valid()) {
            return {false, {}, "'" + name + "' holds the role '" + role +
                                   "', which is held here: a weave is adopted whole or not at "
                                   "all"};
        }
    }
    const ReleaseKind kind = released.kind_;
    LoadResult adopted = kind == ReleaseKind::Move ? adopt_move(*giver, name, roles)
                                                   : adopt_copy(*giver, name, roles);
    if (!adopted.ok) {
        return adopted;
    }
    {
        // Spent: the release holds it no longer, so dropping the release frees nothing.
        const std::lock_guard<std::mutex> hold(adoptions().lock);
        OpenOffer* open = open_offer(offers_, released.offer_.number);
        if (open != nullptr) {
            offers_.erase(offers_.begin() + (open - offers_.data()));
        }
        released.reservation_ = 0;
    }
    const std::uint64_t from = released.giver_;
    released.forget();
    // The one standard word that it came, from the host, for whoever accepts it.
    (void)bus_.publish(Message(to_value(Adopted{name, bus_.roles_of(adopted.id),
                                                std::to_string(from), name_of(kind)})));
    return adopted;
}

LoadResult Kernel::mount_running(const std::string& name, const std::vector<std::string>& roles,
                                 const std::string& path, const Running& running,
                                 const ReadMaking& made, HostAdapter*& mounted) {
    Grant grant;
    const BuildIdentity build(path);
    {
        std::string why;
        if (!ask_admission(AdmissionStage::Open, AdmissionKind::Load, name, path, roles, build,
                           /*declared=*/nullptr, &grant, &why)) {
            return {false, {}, why};
        }
    }
    std::string error;
    std::shared_ptr<LoadedLibrary> lib = open_library(path, error);
    if (!lib) {
        return {false, {}, "open failed: " + error};
    }
    // Each share reads the image's table into one of its own, so the same image is known by the
    // code the tables point at, not by where a table lies. This Kernel's own copy is the one
    // used from here: the giver's goes with the giver's share.
    const ZenWeaveAbi* abi = lib->abi(error);
    if (abi == nullptr) {
        return {false, {}, error};
    }
    if (running.abi != nullptr &&
        (abi->create != running.abi->create || abi->destroy != running.abi->destroy ||
         abi->handle != running.abi->handle || abi->snapshot != running.abi->snapshot)) {
        return {false, {}, "the image at " + path + " is not the one '" + name +
                               "' runs: its code is elsewhere"};
    }
    std::optional<Value> made_with;
    if (!made(*lib, abi, made_with, error)) {
        return {false, {}, "adoption refused: " + error};
    }
    // A box holds what the giver's held, and is this Kernel's own from the start.
    const bool ours = running.box != nullptr;
    void* const instance = ours ? lib->settle(*running.box, std::move(*running.memory), error)
                                : running.instance;
    if (instance == nullptr) {
        return {false, {}, "adoption refused: " + error};
    }
    std::unique_ptr<HostAdapter> adapter;
    bool adapted = false;
    try {
        Manifest mf = reconstruct(abi, instance);
        {
            // What it may say here is this Kernel's policy's to decide, as for a load: nothing
            // the giver granted comes with it (GATE-05 is per bus).
            std::string why;
            if (!ask_admission(AdmissionStage::Speak, AdmissionKind::Load, name, path, roles, build,
                               mf.declared_present ? &mf.declared : nullptr, &grant, &why)) {
                throw DllBoundaryError(why);
            }
            if (!lib->mount(instance, grant, why)) {
                throw DllBoundaryError(why);
            }
        }
        Grant baseline = grant;
        adapter = std::make_unique<HostAdapter>(abi, instance, lib, std::move(mf.accepted),
                                                std::move(mf.state), &bus_, std::move(mf.claims),
                                                std::move(mf.emits), std::move(mf.provides));
        adapted = true;
        HostAdapter* const raw = adapter.get();
        // Until its giver lets it go the instance stays the giver's: a refused registration
        // destroys the adapter and must leave the weave whole.
        if (!ours) {
            raw->give_up();
        }
        const loom::WeaveId id = bus_.register_weave(std::move(adapter), std::move(grant), roles);
        libs_.emplace(name, Loaded{name, std::move(lib), abi, raw, id, std::move(mf.schemas),
                                   std::move(baseline), std::move(made_with), path});
        mounted = raw;
        return {true, id, ""};
    } catch (const std::exception& e) {
        // A giver's instance is kept: it was given up above, or never reached an adapter. A box of
        // this Kernel's own goes, by the adapter that has it or here.
        adapter.reset();
        if (ours && !adapted) {
            destroy_instance(abi, instance);
        }
        return {false, {}, std::string("adoption refused: ") + e.what()};
    }
}

void Kernel::settle(const std::string& name, loom::WeaveId id, HostAdapter& mounted) {
    mounted.own_instance();
    mounted.set_self(id);
    mounted.attach(this, name);
}

LoadResult Kernel::adopt_move(Kernel& giver, const std::string& name,
                              const std::vector<std::string>& roles) {
    const Loaded& from = giver.libs_.at(name);
    const loom::WeaveId was = from.id;
    HostAdapter* const leaving = from.adapter;
    HostAdapter* raw = nullptr;
    const LoadResult mounted = mount_running(
        name, roles, from.path, Running{from.abi, leaving->instance()},
        [&from](const LoadedLibrary&, const ZenWeaveAbi*, std::optional<Value>& made,
                std::string&) {
            made = from.made_with;
            return true;
        },
        raw);
    if (!mounted.ok) {
        return mounted;
    }
    // NOTHING BELOW REFUSES. The weave is registered here; what was waiting for it there comes
    // with it, and it leaves the giver's bus, which ends what it was to answer there (ANS-04).
    const std::string where = kernel_named(identity_) + " as '" + name + "'";
    WaitingEnvelopes waiting = WeaveTransfer::take_waiting(giver.bus_, was, where);
    leaving->give_up();
    std::unique_ptr<loom::Weave> left = giver.bus_.unregister_weave(was);
    left.reset(); // the giver's adapter goes, and takes its record with it; the instance stays
    giver.forget(name);
    settle(name, mounted.id, *raw);
    giver.note_given(GivenAway{name, ReleaseKind::Move, identity_, waiting.seqs});
    WeaveTransfer::deliver_waiting(bus_, mounted.id, std::move(waiting));
    return mounted;
}

LoadResult Kernel::adopt_copy(Kernel& giver, const std::string& name,
                              const std::vector<std::string>& roles) {
    const Loaded& from = giver.libs_.at(name);
    const loom::WeaveId original = from.id;
    const std::string path = from.path;
    // The state shape names all a copy can carry: the copy is what a restart from this state
    // would bring back, and what the original holds outside it stays with the original.
    std::string state;
    try {
        state = giver.bus_.snapshot_bytes(original);
    } catch (const std::exception& e) {
        return {false, {}, "copy refused: the original's state could not be read: " +
                               std::string(e.what())};
    }
    const Creation made = from.made_with ? Creation::of(*from.made_with) : Creation{};
    LoadResult copied = load_impl(name, path, roles, AdmissionKind::Load, nullptr, made);
    if (!copied.ok) {
        return {false, {}, "copy refused: " + copied.error};
    }
    const ReviveOutcome revived = bus_.swap_state(copied.id, state);
    if (!revived.revived) {
        unload(name);
        return {false, {}, "copy refused: this Kernel's gate refused the original's state: " +
                               revived.refusal.message()};
    }
    WaitingEnvelopes waiting = WeaveTransfer::copy_waiting(giver.bus_, original);
    giver.note_given(GivenAway{name, ReleaseKind::Copy, identity_, waiting.seqs});
    WeaveTransfer::deliver_waiting(bus_, copied.id, std::move(waiting));
    return copied;
}

// ---- between two copies of Loom -------------------------------------------------------------

namespace {

void write_to(const ZenByteSink& sink, const std::string& bytes) {
    if (sink.write != nullptr) {
        sink.write(sink.ctx, reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
    }
}

/// Whether `bus` has `id` accept this shape. What it does not accept would be refused at its turn
/// here, and has no shape to be read by on the other side, so it stays to be refused.
bool accepted_by(const Switchboard& bus, WeaveId id, const Schema& shape) {
    for (const auto& each : bus.accepted_schemas(id)) {
        if (each->name() == shape.name() && each->version() == shape.version()) {
            return true;
        }
    }
    return false;
}

} // namespace

extern "C" {

static ZenStatus zen_crossing_open(void* ctx, const char* number, ZenRunningWeave* running,
                                   ZenByteSink release, ZenByteSink why) {
    return seam_guarded([&]() -> ZenStatus {
        std::string said;
        std::string words;
        const ZenStatus st =
            static_cast<const detail::Crossing*>(ctx)->open(number, running, said, words);
        write_to(st == ZEN_OK ? release : why, st == ZEN_OK ? said : words);
        return st;
    });
}

static ZenStatus zen_crossing_take(void* ctx, const char* number, std::uint64_t adopter,
                                   const char* adopter_loom, const char* where,
                                   ZenByteSink waiting, ZenByteSink why) {
    std::string said;
    std::string words;
    const ZenStatus st = seam_guarded([&]() -> ZenStatus {
        return static_cast<detail::Crossing*>(ctx)->take(
            number, adopter, adopter_loom != nullptr ? adopter_loom : "",
            where != nullptr ? where : "another copy of Loom", said, words);
    });
    write_to(st == ZEN_OK ? waiting : why, st == ZEN_OK ? said : words);
    return st;
}

static ZenStatus zen_crossing_box(void* ctx, const char* number, ZenByteSink beside,
                                  ZenByteSink memory, ZenByteSink why) {
    return seam_guarded([&]() -> ZenStatus {
        std::string said;
        std::string held;
        std::string words;
        const ZenStatus st =
            static_cast<const detail::Crossing*>(ctx)->box(number, said, held, words);
        if (st == ZEN_OK) {
            write_to(beside, said);
            write_to(memory, held);
        } else {
            write_to(why, words);
        }
        return st;
    });
}

} // extern "C"

namespace detail {

std::shared_ptr<Crossing> Crossing::of(std::uint64_t giver, const std::string& name,
                                       const std::string& number, ReleaseKind kind,
                                       const ParticipantRef& weave) {
    auto made = std::make_shared<Crossing>();
    made->giver = giver;
    made->name = name;
    made->number = number;
    made->kind = kind;
    made->weave = weave;
    made->door.version = ZEN_HAND_OVER_VERSION;
    made->door.size = sizeof(ZenHandOver);
    made->door.ctx = made.get();
    const std::string digest = digest_of(number);
    std::copy_n(digest.data(), (std::min)(digest.size(), sizeof(made->door.offer_digest) - 1),
                made->door.offer_digest);
    made->door.open = &zen_crossing_open;
    made->door.take = &zen_crossing_take;
    made->door.box = &zen_crossing_box;
    return made;
}

Kernel* Crossing::ready(const char* offered, std::string& why) const {
    // The number first: whoever cannot name it is told nothing of the weave, not even that.
    if (offered == nullptr || !host::constant_time_equal(number, offered)) {
        why = "the release is to another offer";
        return nullptr;
    }
    if (adopted) {
        why = "'" + name + "' was adopted already";
        return nullptr;
    }
    Kernel* from = nullptr;
    {
        Adoptions& all = adoptions();
        const std::lock_guard<std::mutex> hold(all.lock);
        from = all.find(giver);
    }
    if (from == nullptr) {
        why = "the Kernel that released '" + name + "', " + kernel_named(giver) + ", is gone";
        return nullptr;
    }
    if (WeaveTransfer::dispatching(from->bus_)) {
        why = "the giver's bus is dispatching: '" + name + "' is adopted between turns";
        return nullptr;
    }
    auto it = from->libs_.find(name);
    if (it == from->libs_.end() || from->status(name) != ArtifactStatus::Live ||
        from->bus_.participant(it->second.id) != weave) {
        why = kernel_named(giver) + " no longer runs the weave it released as '" + name + "'";
        return nullptr;
    }
    return from;
}

ZenStatus Crossing::open(const char* offered, ZenRunningWeave* running, std::string& release,
                         std::string& why) const {
    Kernel* const from = ready(offered, why);
    if (from == nullptr) {
        return ZEN_ERR_REFUSED;
    }
    const Kernel::Loaded& rec = from->libs_.at(name);
    HandOverRelease said;
    said.name = name;
    said.kind = name_of(kind);
    said.path = rec.path;
    said.roles = from->bus_.roles_of(rec.id);
    said.giver = std::to_string(giver);
    said.loom = Kernel::loom_mark();
    if (rec.made_with) {
        said.made_with = as_field(serialize(*rec.made_with));
    }
    if (kind == ReleaseKind::Copy) {
        try {
            said.state = as_field(from->bus_.snapshot_bytes(rec.id));
        } catch (const std::exception& e) {
            why = "the original's state could not be read: " + std::string(e.what());
            return ZEN_ERR_REFUSED;
        }
    } else if (running == nullptr || !ZEN_ABI_REACHES(running, ZenRunningWeave, instance)) {
        why = "the adopter names no place for the running weave";
        return ZEN_ERR_REFUSED;
    } else if (rec.lib->boxed()) {
        said.boxed = true;
    } else {
        running->abi = rec.abi;
        running->instance = rec.adapter->instance();
    }
    release = bytes_of(said);
    return ZEN_OK;
}

ZenStatus Crossing::box(const char* offered, std::string& beside, std::string& memory,
                        std::string& why) const {
    Kernel* const from = ready(offered, why);
    if (from == nullptr) {
        return ZEN_ERR_REFUSED;
    }
    const Kernel::Loaded& rec = from->libs_.at(name);
    HandOverBox said;
    if (!rec.lib->carry(rec.adapter->instance(), said, memory, why)) {
        why = "'" + name + "' does not go as it runs: " + why;
        return ZEN_ERR_REFUSED;
    }
    beside = bytes_of(said);
    return ZEN_OK;
}

ZenStatus Crossing::take(const char* offered, std::uint64_t adopter,
                         const std::string& adopter_loom, const std::string& where,
                         std::string& out, std::string& why) {
    Kernel* const from = ready(offered, why);
    if (from == nullptr) {
        return ZEN_ERR_REFUSED;
    }
    HostAdapter* const leaving = from->libs_.at(name).adapter;
    const WeaveId was = from->libs_.at(name).id;
    WaitingEnvelopes waiting;
    const auto readable = [from, was](const Schema& shape) {
        return accepted_by(from->bus_, was, shape);
    };
    if (kind == ReleaseKind::Copy) {
        waiting = WeaveTransfer::copy_waiting(from->bus_, was, readable);
    } else {
        waiting = WeaveTransfer::take_waiting(from->bus_, was, where, readable);
        if (!from->libs_.at(name).lib->boxed()) {
            leaving->give_up(); // a box is this Kernel's own, and ends here
        }
        std::unique_ptr<loom::Weave> left = from->bus_.unregister_weave(was);
        left.reset(); // the giver's adapter goes, with its record; the instance is the adopter's
        from->forget(name);
    }
    adopted = true;
    {
        Adoptions& all = adoptions();
        const std::lock_guard<std::mutex> hold(all.lock);
        all.free_elsewhere(number); // spent, and the release holds it no longer
    }
    // It has left, so nothing below may answer that it has not: what cannot be written down is
    // missed on the other side, which says so.
    try {
        HandOverWaiting said;
        for (const WaitingEnvelopes::One& one : waiting.envelopes) {
            said.envelopes.push_back({one.role, static_cast<std::int64_t>(one.notice),
                                      static_cast<std::int64_t>(one.msg.correlation),
                                      as_field(serialize(one.msg.payload))});
        }
        for (const AskFacts& ask : waiting.ended) {
            said.ended.push_back({static_cast<std::int64_t>(ask.attempt),
                                  static_cast<std::int64_t>(ask.target.value), ask.role, ask.shape,
                                  static_cast<std::int64_t>(ask.version),
                                  static_cast<std::int64_t>(ask.correlation)});
        }
        out = bytes_of(said);
        from->note_given(GivenAway{name, kind, adopter, std::move(waiting.seqs), adopter_loom});
    } catch (...) {
        out.clear();
    }
    return ZEN_OK;
}

} // namespace detail

bool Released::valid() const noexcept {
    return reservation_ != 0 && (!crossing_ || !crossing_->adopted);
}

const ZenHandOver* Released::between_looms() const noexcept {
    return valid() && crossing_ ? &crossing_->door : nullptr;
}

LoadResult Kernel::adopt(const ZenHandOver* release) {
    if (release == nullptr) {
        return {false, {}, "nothing to adopt: there is no release"};
    }
    if (release->version != ZEN_HAND_OVER_VERSION ||
        !ZEN_ABI_REACHES(release, ZenHandOver, take) || release->open == nullptr ||
        release->take == nullptr) {
        return {false, {}, "the release is of another version of the hand-over between copies of "
                           "Loom: it says version " +
                               std::to_string(release->version) + ", and this Loom reads version " +
                               std::to_string(ZEN_HAND_OVER_VERSION)};
    }
    if (WeaveTransfer::dispatching(bus_)) {
        return {false, {}, "this Kernel's bus is dispatching: a weave is adopted between turns"};
    }
    // Which of this Kernel's offers it is for, by the digest. Only then is its number said, and
    // only to this door, whose maker had to know it.
    std::string number;
    {
        const char* const from = release->offer_digest;
        const std::string digest(from, std::find(from, from + sizeof(release->offer_digest), '\0'));
        const std::lock_guard<std::mutex> hold(adoptions().lock);
        for (const OpenOffer& open : offers_) {
            if (open.reserved_by == 0 && host::constant_time_equal(digest_of(open.number), digest)) {
                number = open.number;
            }
        }
    }
    if (number.empty()) {
        return {false, {}, "the release is to no offer that is open here: it is another Kernel's, "
                           "or was spent or withdrawn"};
    }
    detail::HandOverRelease said;
    ZenRunningWeave running{sizeof(ZenRunningWeave), nullptr, nullptr};
    {
        HostBytes release_bytes;
        HostBytes words;
        if (release->open(release->ctx, number.c_str(), &running,
                          ZenByteSink{&release_bytes, &zen_host_sink},
                          ZenByteSink{&words, &zen_host_sink}) != ZEN_OK) {
            return {false, {}, "the giver refuses: " + words.bytes};
        }
        std::string why;
        if (release_bytes.lost || !detail::read(release_bytes.bytes, said, why)) {
            return {false, {}, "what the release says does not pass this Kernel's gate: " + why};
        }
    }
    const bool moves = said.kind == name_of(ReleaseKind::Move);
    if (said.name.empty() || (!moves && said.kind != name_of(ReleaseKind::Copy))) {
        return {false, {}, "the release names no weave, or is neither a move nor a copy"};
    }
    if (libs_.count(said.name) != 0) {
        return {false, {}, "already loaded: " + said.name};
    }
    for (const std::string& role : said.roles) {
        if (bus_.role_holder(role).valid()) {
            return {false, {}, "'" + said.name + "' holds the role '" + role +
                                   "', which is held here: a weave is adopted whole or not at "
                                   "all"};
        }
    }
    std::string waiting;
    const LoadResult adopted = moves ? move_between(*release, number, said, running, waiting)
                                     : copy_between(*release, number, said, waiting);
    if (!adopted.ok) {
        return adopted;
    }
    {
        const std::lock_guard<std::mutex> hold(adoptions().lock);
        OpenOffer* open = open_offer(offers_, number);
        if (open != nullptr) {
            offers_.erase(offers_.begin() + (open - offers_.data()));
        }
    }
    TakenIn taken;
    taken.name = said.name;
    taken.kind = moves ? ReleaseKind::Move : ReleaseKind::Copy;
    taken.loom = said.loom;
    (void)std::from_chars(said.giver.data(), said.giver.data() + said.giver.size(), taken.from);
    taken.refused = deliver_from_bytes(adopted.id, waiting);
    if (taken_.size() >= kMaxGivenAwayKept) {
        taken_.erase(taken_.begin());
    }
    taken_.push_back(std::move(taken));
    (void)bus_.publish(Message(to_value(Adopted{said.name, bus_.roles_of(adopted.id),
                                                said.loom + "/" + said.giver, said.kind})));
    return adopted;
}

namespace {

/// The adopter runs it: the giver lets it go, or keeps it and says why.
bool let_go(const ZenHandOver& door, const std::string& number, std::uint64_t adopter,
            const std::string& name, std::string& waiting, std::string& why) {
    const std::string where =
        kernel_named(adopter) + " of another copy of Loom as '" + name + "'";
    HostBytes held;
    HostBytes words;
    const std::string mark(Kernel::loom_mark());
    if (door.take(door.ctx, number.c_str(), adopter, mark.c_str(), where.c_str(),
                  ZenByteSink{&held, &zen_host_sink}, ZenByteSink{&words, &zen_host_sink}) !=
        ZEN_OK) {
        why = "the giver kept it: " + words.bytes;
        return false;
    }
    if (!held.lost) {
        waiting = std::move(held.bytes);
    }
    return true;
}

} // namespace

LoadResult Kernel::move_between(const ZenHandOver& door, const std::string& number,
                                const detail::HandOverRelease& said,
                                const ZenRunningWeave& running, std::string& waiting) {
    Running runs{running.abi, running.instance};
    detail::HandOverBox beside;
    HostBytes memory;
    if (said.boxed) {
        HostBytes bytes;
        HostBytes words;
        std::string why;
        if (!ZEN_ABI_REACHES(&door, ZenHandOver, box) || door.box == nullptr) {
            return {false, {}, "the giver's copy of Loom does not say what '" + said.name +
                                   "' holds in its box"};
        }
        if (door.box(door.ctx, number.c_str(), ZenByteSink{&bytes, &zen_host_sink},
                     ZenByteSink{&memory, &zen_host_sink},
                     ZenByteSink{&words, &zen_host_sink}) != ZEN_OK) {
            return {false, {}, "the giver refuses: " + words.bytes};
        }
        if (bytes.lost || memory.lost || !detail::read(bytes.bytes, beside, why)) {
            return {false, {}, "what the giver says of the box does not pass this Kernel's gate: " +
                                   why};
        }
        runs = Running{nullptr, nullptr, &beside, &memory.bytes};
    } else if (running.abi == nullptr || running.instance == nullptr ||
               !ZEN_ABI_REACHES(running.abi, ZenWeaveAbi, handle)) {
        return {false, {}, "the release of '" + said.name + "' names no running weave"};
    }
    HostAdapter* raw = nullptr;
    const LoadResult mounted = mount_running(
        said.name, said.roles, said.path, runs,
        [&said](const LoadedLibrary& lib, const ZenWeaveAbi* abi, std::optional<Value>& made,
                std::string& error) {
            std::string declared;
            return declared_creation(lib, abi, declared, error) &&
                   judge_creation(declared,
                                  Creation::canonical(detail::from_field(said.made_with)), made,
                                  error);
        },
        raw);
    if (!mounted.ok) {
        return mounted;
    }
    std::string why;
    if (!let_go(door, number, identity_, said.name, waiting, why)) {
        // As if it had never been mounted. The record goes first, while its adapter is there to
        // be detached; the adapter goes without a library's instance, which is its giver's, and
        // with a box, which was made here.
        forget(said.name);
        bus_.unregister_weave(mounted.id).reset();
        return {false, {}, why};
    }
    settle(said.name, mounted.id, *raw);
    return mounted;
}

LoadResult Kernel::copy_between(const ZenHandOver& door, const std::string& number,
                                const detail::HandOverRelease& said, std::string& waiting) {
    const LoadResult copied =
        load_impl(said.name, said.path, said.roles, AdmissionKind::Load, nullptr,
                  Creation::canonical(detail::from_field(said.made_with)));
    if (!copied.ok) {
        return {false, {}, "copy refused: " + copied.error};
    }
    const ReviveOutcome revived = bus_.swap_state(copied.id, detail::from_field(said.state));
    std::string why;
    if (!revived.revived) {
        why = "copy refused: this Kernel's gate refused the original's state: " +
              revived.refusal.message();
    } else if (let_go(door, number, identity_, said.name, waiting, why)) {
        return copied;
    }
    unload(said.name);
    return {false, {}, why};
}

std::vector<std::string> Kernel::deliver_from_bytes(loom::WeaveId id, const std::string& waiting) {
    std::vector<std::string> refused;
    detail::HandOverWaiting said;
    std::string why;
    if (!detail::read(waiting, said, why)) {
        refused.push_back("what waited for it could not be read: " + why);
        return refused;
    }
    WaitingEnvelopes read;
    for (const detail::HandOverEnvelope& each : said.envelopes) {
        const Unverified u = parse(detail::from_field(each.payload));
        const std::shared_ptr<const Schema> door =
            bus_.resolve_schema(u.claimed_name(), u.claimed_version());
        const auto kind = static_cast<Provenance::Kind>(each.notice);
        const bool notice = kind == Provenance::Kind::DispatchRefusal ||
                            kind == Provenance::Kind::AskEnded;
        if (!door || (!notice && kind != Provenance::Kind::None)) {
            refused.push_back(u.claimed_name() + " v" + std::to_string(u.claimed_version()) +
                              (door ? ": no notice this Loom knows" : ": no such shape here"));
            continue;
        }
        Admission in = admit(u, door, bus_.registry());
        if (!in.ok()) {
            refused.push_back(u.claimed_name() + " v" + std::to_string(u.claimed_version()) +
                              ": " + in.first_error().message());
            continue;
        }
        read.envelopes.push_back(WaitingEnvelopes::One{
            Message(std::move(in).value(), WeaveId{}, WeaveId{},
                    static_cast<std::uint64_t>(each.correlation)),
            each.role, kind});
    }
    for (const detail::HandOverAsk& each : said.ended) {
        AskFacts ask;
        ask.attempt = static_cast<std::uint64_t>(each.attempt);
        ask.target = WeaveId{static_cast<std::uint64_t>(each.target)};
        ask.role = each.role;
        ask.shape = each.shape;
        ask.version = static_cast<std::uint32_t>(each.version);
        ask.correlation = static_cast<std::uint64_t>(each.correlation);
        read.ended.push_back(std::move(ask));
    }
    WeaveTransfer::deliver_waiting(bus_, id, std::move(read));
    return refused;
}

void Kernel::note_given(GivenAway given) {
    if (given_.size() >= kMaxGivenAwayKept) {
        given_.erase(given_.begin());
    }
    given_.push_back(std::move(given));
}

bool Kernel::unload_role(const std::string& role) {
    if (role.empty()) {
        return false; // "no role" is not a role; never unload an unbound weave by it
    }
    // THE BUS'S ROLE TABLE IS THE AUTHORITY, so a role that moved by admission
    // selects the weave that holds it now, not whoever was loaded under it.
    const Loaded* rec = record_for(bus_.role_holder(role));
    if (rec == nullptr) {
        return false; // unheld, or held by a native weave that is not ours to unload
    }
    return unload(rec->name); // the unregister releases every role the artifact holds
}

bool Kernel::release_role(const std::string& role) {
    if (role.empty()) {
        return false;
    }
    // As unload_role, the bus's table names the holder; only one of ours is ours to change.
    const loom::WeaveId holder = bus_.role_holder(role);
    if (record_for(holder) == nullptr) {
        return false;
    }
    return bus_.release_role(holder, role) == loom::RoleRelease::Released;
}

loom::WeaveId Kernel::weave_id(const std::string& name) const {
    auto it = libs_.find(name);
    return it == libs_.end() ? loom::WeaveId{} : it->second.id;
}

std::vector<std::string> Kernel::roles_of(const std::string& name) const {
    auto it = libs_.find(name);
    // Derived, never remembered: the Switchboard is the only thing that moves or
    // ends a role, so it is the only thing that can answer for one.
    return it == libs_.end() ? std::vector<std::string>{} : bus_.roles_of(it->second.id);
}

ArtifactStatus Kernel::status(const std::string& name) const {
    auto it = libs_.find(name);
    if (it == libs_.end()) {
        return ArtifactStatus::NotLoaded;
    }
    const loom::WeaveId id = it->second.id;
    if (bus_.weave(id) == nullptr) {
        return ArtifactStatus::Unregistered;
    }
    if (!bus_.alive(id)) {
        return ArtifactStatus::Dead; // aliveness is the coarser fact; it outranks the seal
    }
    return bus_.sealed(id) ? ArtifactStatus::Sealed : ArtifactStatus::Live;
}

Kernel::RoleQuery Kernel::query_role(const std::string& role, const std::string& shape_name,
                                     std::uint32_t shape_version) const {
    RoleQuery out;
    if (role.empty()) {
        return out; // "no role" is not a role
    }
    // Who holds it is the BUS's answer; whether that holder is one of ours is the
    // only part the Kernel decides, and it is what the documented `holder == 0`
    // means. A native holder answers the same as an unheld role, deliberately.
    const Loaded* rec = record_for(bus_.role_holder(role));
    if (rec == nullptr) {
        return out;
    }
    out.holder = rec->id;
    out.accepts = accepts(rec->id, shape_name, shape_version);
    out.roles = bus_.roles_of(rec->id);
    return out;
}

Kernel::HolderFacts Kernel::holder_of(const std::string& role, const std::string& shape_name,
                                      std::uint32_t shape_version) const {
    HolderFacts out;
    if (role.empty()) {
        return out;
    }
    const loom::WeaveId holder = bus_.role_holder(role);
    if (!holder.valid()) {
        return out;
    }
    out.holder = bus_.participant(holder);
    out.loaded = record_for(holder) != nullptr;
    out.accepts = accepts(holder, shape_name, shape_version);
    out.roles = bus_.roles_of(holder);
    out.emitted = bus_.emitted_schemas(holder);
    return out;
}

Kernel::ParticipantFacts Kernel::participant_facts(loom::WeaveId id) const {
    ParticipantFacts out;
    if (!id.valid()) {
        return out;
    }
    out.who = bus_.participant(id);
    out.present = out.who.valid() && bus_.alive(id);
    out.loaded = out.present && record_for(id) != nullptr;
    out.roles = out.present ? bus_.roles_of(id) : std::vector<std::string>{};
    return out;
}

bool Kernel::accepts(loom::WeaveId id, const std::string& shape_name,
                     std::uint32_t shape_version) const {
    // The accept-set the bus published for this weave at registration — the same
    // list the kernel reconstructed from the library's own manifest, and the same
    // list delivery is matched against. Asking the bus rather than caching it
    // here keeps one truth; an id the bus does not know answers with an empty
    // set, which is the clean false this must give.
    return declares(bus_.accepted_schemas(id), shape_name, shape_version);
}

bool Kernel::is_loaded(const std::string& name) const { return libs_.count(name) != 0; }

std::vector<std::string> Kernel::loaded() const {
    std::vector<std::string> names;
    names.reserve(libs_.size());
    for (const auto& entry : libs_) {
        names.push_back(entry.first);
    }
    return names;
}

} // namespace loom
