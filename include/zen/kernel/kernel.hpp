// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#ifndef ZEN_KERNEL_KERNEL_HPP
#define ZEN_KERNEL_KERNEL_HPP

#include <zen/kernel/abi.h>
#include <zen/kernel/admission.hpp>
#include <zen/kernel/creation.hpp>
#include <zen/kernel/hand_over.h>
#include <zen/registry.hpp>
#include <zen/switchboard/switchboard.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace loom {

class HostAdapter;   // host-side Weave wrapping a loaded library instance
class LoadedLibrary; // one open dynamic library, closed when the last holder lets go
namespace detail {
struct Crossing;        // a release's half of the door to another copy of Loom
struct HandOverRelease; // what such a release says (src/kernel/crossing.hpp)
struct HandOverBox;     // and what a boxed weave holds beside its memory
} // namespace detail

/// Thrown host-side when a library hands back bytes that fail the gate, or a thunk reports an
/// error; the Kernel turns it into a clean result.
class DllBoundaryError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/// What this Kernel can say about one artifact name (KERN-03). `is_loaded()` is true of a live
/// service, a sealed candidate, an incumbent sealed for retirement and a dead weave alike; only
/// the first is a participant. Derived from the Switchboard each time it is asked.
enum class ArtifactStatus : std::uint8_t {
    NotLoaded,    ///< this Kernel holds no artifact under that name
    Live,         ///< loaded, registered, alive, unsealed: an ordinary participant
    Sealed,       ///< loaded and alive, but outside the world — a prepared candidate,
                  ///< or an incumbent sealed for private retirement
    Dead,         ///< loaded and registered, but killed and awaiting revival
    /// Loaded here, but no longer on the Switchboard: a host took the adapter through
    /// `unregister_weave` and still holds it, so the library is open.
    Unregistered,
};

const char* name_of(ArtifactStatus s) noexcept;

/// The host's artifact lifetime ledger: every dynamic instance created and destroyed and every
/// library opened and closed, counted process-wide where each happens, so a test can assert
/// each happened exactly once by taking a difference across an operation. Diagnostics only:
/// nothing reads it to decide anything, and it is never reset.
///
/// The last three count a kernel built with LOOM_ENABLE_WASM's WebAssembly backend, and stay zero
/// elsewhere: a module compiled is a module the backend did not already hold, and a store is one
/// instance's own memory and state, opened for a weave or for the one check made when a module is
/// opened.
struct KernelLifetimeCounts {
    std::uint64_t instances_created = 0;   ///< makings that yielded an instance
    std::uint64_t instances_destroyed = 0; ///< abi->destroy() calls the host made
    std::uint64_t libraries_opened = 0;    ///< libraries (dlopen/LoadLibrary) and modules opened
    std::uint64_t libraries_closed = 0;    ///< libraries (dlclose/FreeLibrary) and modules closed
    std::uint64_t modules_compiled = 0;    ///< WebAssembly modules compiled
    std::uint64_t stores_opened = 0;       ///< WebAssembly stores opened
    std::uint64_t stores_closed = 0;       ///< WebAssembly stores closed
};

KernelLifetimeCounts kernel_lifetime_counts() noexcept;

/// Let go of what this copy of Loom keeps for the next WebAssembly module: the ones compiled last
/// and their runtime, which the next open makes again. For a host about to close an image with a
/// Loom of its own in it. False when an open module or a boxed weave needs them, and they stay. A
/// build without the backend keeps nothing, and answers true.
bool let_go_of_modules();

struct LoadResult {
    bool ok = false;
    loom::WeaveId id{};
    std::string error;
};

/// One Kernel's offer to take a weave that another Kernel in this process lets go
/// (`Kernel::offer_adoption`): the offering Kernel's `identity()` and a number from the
/// operating system's random source, which that Kernel alone remembers until the offer is spent
/// by an adoption or withdrawn. A value to hand to the giver, and no more: knowing it lets a
/// giver release a weave to it, and only its maker can adopt what is released to it. Empty
/// (`valid()` false) when no offer could be made.
struct AdoptionOffer {
    std::uint64_t kernel = 0; ///< the offering Kernel's identity, in its copy of Loom
    std::string number;       ///< 32 hexadecimal digits, or empty
    /// The mark of the copy of Loom the offering Kernel is in (`Kernel::loom_mark`); empty means
    /// the giver's own.
    std::string loom{};
    bool valid() const noexcept { return kernel != 0 && !number.empty(); }

    /// The offer as one line of text, for a host to carry to another copy of Loom, and read back;
    /// an empty offer for text that is none.
    std::string text() const;
    static AdoptionOffer from_text(std::string_view text);
};

/// What a release hands to its offer: the weave itself, which leaves the giver (`Move`), or a
/// new instance of the same image made from its state, which leaves the original running
/// (`Copy`).
enum class ReleaseKind : std::uint8_t { Move, Copy };
const char* name_of(ReleaseKind kind) noexcept;

/// A weave released to one offer (`Kernel::release`, `Kernel::copy`), for its offer's maker to
/// take (`Kernel::adopt`): it names the giver, the weave as the giver's bus knows it then, the
/// offer and the kind. It holds the offer for itself, so no other release can be made to it.
/// Move-only, so there is one of it; a moved-from one, or a default one, holds nothing and is
/// refused by every Kernel. Releasing changes nothing on the giver's bus: the weave goes on
/// serving there until it is adopted, and a release dropped unadopted frees its offer.
///
/// One made to an offer of another copy of Loom in the process is taken by that copy's Kernel
/// through the door `between_looms()` hands out, which this object keeps: it outlives the
/// adoption, and is empty after one.
class Released {
public:
    Released() = default;
    Released(Released&& other) noexcept;
    Released& operator=(Released&& other) noexcept;
    Released(const Released&) = delete;
    Released& operator=(const Released&) = delete;
    ~Released();

    bool valid() const noexcept;
    const std::string& name() const noexcept { return name_; }   ///< its name on the giver
    std::uint64_t giver() const noexcept { return giver_; }      ///< the giver's identity
    const AdoptionOffer& offer() const noexcept { return offer_; }
    ReleaseKind kind() const noexcept { return kind_; }

    /// The door by which a Kernel of another copy of Loom adopts it (`Kernel::adopt(const
    /// ZenHandOver*)`), good while this object is; null for a release to an offer made in this
    /// copy, and for an empty one.
    const ZenHandOver* between_looms() const noexcept;

private:
    friend class Kernel;
    void forget() noexcept;

    std::string name_;
    std::uint64_t giver_ = 0;
    AdoptionOffer offer_{};
    ReleaseKind kind_ = ReleaseKind::Move;
    /// The participant released, as the giver's bus knew it at the release: a weave reloaded,
    /// revived or replaced since is not the one released.
    loom::ParticipantRef weave_{};
    /// Which release holds the offer; 0 for none.
    std::uint64_t reservation_ = 0;
    /// The door and what it answers from, for an offer of another copy's; else null.
    std::shared_ptr<detail::Crossing> crossing_;
};

/// What a Kernel did with the envelopes that were waiting for a weave it gave to another, kept
/// on the giver (`Kernel::given_away`): which weave, to whom, as a move or a copy, and the seqs
/// of those envelopes on its bus, in their order: moved with it, or duplicated for the copy.
struct GivenAway {
    std::string name;
    ReleaseKind kind = ReleaseKind::Move;
    std::uint64_t to = 0;           ///< the adopter's identity
    std::vector<std::uint64_t> seqs; ///< moved, or duplicated, in their order
    std::string loom{};             ///< the mark of the adopter's copy of Loom; empty for this one
};

/// What a Kernel took from a Kernel of another copy of Loom, kept on the adopter
/// (`Kernel::taken_in`): which weave, from whom, and each envelope that waited for it and could
/// not be delivered here, in the gate's words, since on the giver it is decided as moved.
struct TakenIn {
    std::string name;
    ReleaseKind kind = ReleaseKind::Move;
    std::uint64_t from = 0; ///< the giver's identity in its copy of Loom
    std::string loom;       ///< that copy's mark
    std::vector<std::string> refused;
};

struct ReloadResult {
    bool ok = false;               ///< the operation completed without a hard error
    bool reloaded = false;         ///< the Weave is now running the new library, state restored
    bool version_mismatch = false; ///< the new library's state schema version differs (clean refusal)
    std::string error;
};

/// Loads Weaves from dynamic libraries and hosts them on a Switchboard: an owned object, not a
/// singleton. It adds only the library boundary: everything a library hands back crosses as
/// bytes and is re-admitted through the gate. The Switchboard must outlive the Kernel.
///
/// The ownership of one dynamic artifact (KERN-02), one owner per link:
///
///   LoadedLibrary    the open library, shared by this Kernel's record and the adapter, and
///                    closed once, when the last holder lets go, so it cannot close while its
///                    code could run.
///   HostAdapter      the loom::Weave wrapping the instance, owned by the Switchboard from
///                    registration; its destructor destroys the instance.
///   Kernel::Loaded   the record: name, library, ABI, and a non-owning pointer to the adapter.
///
/// A record never outlives its adapter: the adapter's destructor erases it, and dropping a
/// record detaches the adapter first. An adapter may outlive its record, when a host took it
/// through `unregister_weave`: detached, it reaps nothing and keeps its share of the library
/// (`ArtifactStatus::Unregistered`). The detach and the identity check in `adapter_destroyed`
/// each cover the other, and the namesake-load case pins the pair. The adapter's destructor is
/// the removal notification, whoever destroyed it, so the Switchboard needs no hook.
/// docs/reference/kernel.md
class Kernel {
public:
    explicit Kernel(loom::Switchboard& bus);
    ~Kernel();

    /// The containment this hosting mode actually provides to a library it loads. The
    /// in-process Kernel isolates no library on any platform; out-of-process isolation is the
    /// isolation host's, on Linux only, and the Windows backend is an explicit development
    /// opt-in. A WebAssembly module is held in a box, and `containment(name)` says its line.
    static constexpr const char* containment_note() {
#if defined(_WIN32)
        // ASCII only, deliberately: this line prints before any console setup
        // (codepage, VT) exists, so it must render on the barest conhost.
        return "unisolated; process-level only; no sandbox (Windows development/demo "
               "backend - isolation and the OS sandbox are Linux-only)";
#else
        return "in-process; trusted; no OS sandbox (out-of-process isolation is the "
               "isolation host's job)";
#endif
    }

    Kernel(const Kernel&) = delete;
    Kernel& operator=(const Kernel&) = delete;

    /// As the one-argument constructor, installing `policy` at once: a Kernel that is a member
    /// cannot call `admit_with` from a member initializer.
    Kernel(loom::Switchboard& bus, AdmissionPolicy policy);

    /// Install the host's admission policy, which decides what a loaded artifact may do
    /// (`zen/kernel/admission.hpp`). Until one is installed every policy-mediated load refuses
    /// and says nobody has decided. An empty policy resets to `admit_nothing()`, so clearing the
    /// policy never means trusting everything.
    void admit_with(AdmissionPolicy policy);

    /// The policy currently installed, for a host that wants to hand the same one
    /// to a second Kernel. Never null.
    const AdmissionPolicy& admission_policy() const noexcept { return admit_; }

    /// Load `path`, mount its Weave under `name`, and return its id, asking the installed
    /// admission policy what it may do. A non-empty `role` binds the Weave to that role (the
    /// set overload with a set of one), and load is the only moment one can be bound; a role
    /// already held is a clean failure and the incumbent keeps it.
    ///
    /// The policy is asked twice: before the library is opened (`AdmissionStage::Open`: may this
    /// file's code run here?), and after its manifest crosses the gate, before it is registered
    /// (`AdmissionStage::Speak`: what may it say?). Either refusal is a `LoadResult` failure
    /// with the policy's reason; after an `Open` refusal no code from the file has run. A load
    /// asked for by message through the control door lands here.
    /// to load something is asking the host's policy, not the Kernel's good nature.
    LoadResult load(const std::string& name, const std::string& path,
                    const std::string& role = "");

    /// As `load`, binding the Weave to every role in `roles`, all or none: a held name, an
    /// empty one, one named twice, or more than `Switchboard::kMaxRolesPerWeave` is a clean
    /// failure that binds none of them, and every incumbent keeps its role. The policy is asked
    /// about the whole set (`AdmissionRequest::roles`).
    /// MSG-13; docs/laws/messaging-laws.md
    LoadResult load(const std::string& name, const std::string& path,
                    const std::vector<std::string>& roles);

    /// As `load`, with the host naming the grant and bypassing the policy: the call site is the
    /// decision the policy would make, in code the host owns. The policy governs the loads a host
    /// did not write, the ones that arrive as messages. The grant's floor is empty, so a loaded
    /// weave that should observe Senses is granted that here.
    LoadResult load(const std::string& name, const std::string& path, const std::string& role,
                    Grant grant);
    LoadResult load(const std::string& name, const std::string& path,
                    const std::vector<std::string>& roles, Grant grant);

    /// As `load`, the weave made with `creation`: admitted by the gate against the shape the
    /// artifact declares (`describe_creation`) before the weave is made, and refused with the load,
    /// in the gate's words, when it does not admit, when the artifact declares a shape and the
    /// load names none, or when it declares none and the load names one.
    LoadResult load(const std::string& name, const std::string& path,
                    const std::vector<std::string>& roles, const Creation& creation);
    LoadResult load(const std::string& name, const std::string& path,
                    const std::vector<std::string>& roles, const Creation& creation, Grant grant);

    /// The value `name` was made with, as the gate admitted it; empty for one made with none or
    /// not loaded.
    std::optional<loom::Value> made_with(const std::string& name) const;

    /// Hot-reload `name` from `new_path`: snapshot the live Weave, swap the library behind the
    /// same WeaveId, and revive from the snapshot through the gate.
    ///
    /// The whole contract must match, or the reload is refused before the incumbent is touched:
    /// the state schema exactly, and the accepted-message schemas as an exact set, since the bus
    /// keeps routing by the accept-set it recorded at registration. Changing a contract is
    /// replacement's business. The candidate's closure is checked against the bus's live
    /// vocabulary first too, and a refused candidate's shapes leave with it (LIFE-08): nothing
    /// about the incumbent, its routing or the Loom's vocabulary changes.
    ///
    /// Not transactional past that point: the incumbent's instance is destroyed before revival
    /// is known to succeed, so a candidate whose revive() fails leaves it unavailable. Prepared
    /// replacement is the transactional path (PR-01..09).
    ///
    /// Reloading a weave a prepared replacement bound as its candidate ends that transaction,
    /// which discards the artifact; this reports `reloaded == false` with the reason, and closes
    /// what it opened.
    ///
    /// The admission policy is asked about the new bytes at both stages with
    /// `AdmissionKind::Reload`. Only its yes or no counts: the WeaveId and its baseline grant are
    /// kept (GATE-05), so a policy that will not let the new code run under the old authority
    /// means the artifact must be replaced, not reloaded.
    ReloadResult reload_from(const std::string& name, const std::string& new_path);

    /// Load an artifact as a prepared candidate (PR-01): everything an ordinary load does, then
    /// sealed, so it receives no publication, ordinary send or role traffic and may speak only to
    /// `coordinator`. Every refusal an ordinary load can give happens here first, before the
    /// live world is touched. It holds no role until `commit_candidate`. Asks the admission
    /// policy as `load` does, with `AdmissionKind::Candidate`.
    LoadResult load_candidate(const std::string& name, const std::string& path,
                              loom::WeaveId coordinator);

    /// As `load_candidate`, with the host's grant and no policy, as the four-argument `load`.
    LoadResult load_candidate(const std::string& name, const std::string& path,
                              loom::WeaveId coordinator, Grant grant);

    /// As `load_candidate`, the candidate made with `creation` as `load` makes one: a prepared
    /// replacement is a new weave, so it names its own value.
    LoadResult load_candidate(const std::string& name, const std::string& path,
                              loom::WeaveId coordinator, const Creation& creation);

    /// Unseal `candidate_name` and move `role` to it, as one change to what delivery can see
    /// (PR-07). False, changing nothing, unless the candidate is a live sealed weave and
    /// `incumbent_name` holds the role and no other: a commit moves one role.
    bool commit_candidate(const std::string& incumbent_name, const std::string& candidate_name,
                          const std::string& role);

    /// Release this artifact: its Weave leaves the bus, its instance is destroyed, then its
    /// library is closed, and no call order can invert that, since the close happens when the
    /// last share goes. False if this Kernel holds no such name, including one a transaction
    /// already discarded. If a host took the adapter through `unregister_weave` and still holds
    /// it, this gives up the name and this Kernel's share and closes nothing: the adapter
    /// closes the library when it goes.
    bool unload(const std::string& name);

    // ---- handing a weave to another Kernel in this process ---------------------------------
    // One weave, to one target: the target offers, the giver releases to that offer, and only the
    // target adopts what was released to it, once. Each step is made between turns, never while
    // either Kernel's bus is dispatching, from the one thread that drives both. Within one process
    // native code shares one address space: this keeps a Kernel that uses these calls from taking
    // a weave meant for another, and does not stop code that reads memory, as a grant bounds
    // speech only. The two Kernels may be of two copies of Loom, built apart: then the offer goes
    // as text and the release through a C door, and all of the above holds.
    // KERN-06; docs/reference/kernel.md#handing-a-weave-to-another-kernel

    /// This Kernel's identity in this copy of Loom: never 0, and never another Kernel's of this
    /// copy, before or after.
    std::uint64_t identity() const noexcept { return identity_; }

    /// The mark of this copy of Loom: 16 hexadecimal digits from the operating system's random
    /// source, the same for every Kernel of the copy and another in every other copy. A program
    /// and a library that each link Loom hold two copies.
    static std::string_view loom_mark() noexcept;

    /// The most offers a Kernel holds open at once. Past it `offer_adoption` makes none.
    static constexpr std::size_t kMaxOpenOffers = 16;

    /// Offer to adopt one weave: an offer naming this Kernel and a new number from the
    /// operating system's random source, open until a weave released to it is adopted here or
    /// it is withdrawn. Empty when `kMaxOpenOffers` are open, or the random source gave nothing.
    AdoptionOffer offer_adoption();

    /// Close an offer this Kernel made and nothing adopted, whether or not something was released
    /// to it: what was released to it can no longer be adopted. False, changing nothing, for an
    /// offer that is not open here.
    bool withdraw_offer(const AdoptionOffer& offer);

    /// Release the weave loaded as `name` to `offer` as a move: `*out` holds the release, for the
    /// offer's maker to adopt. False, changing nothing, with `*why` saying which: this Kernel's
    /// bus is dispatching; no live, unsealed weave is loaded as `name`; the offer is this
    /// Kernel's own; no Kernel of this copy of Loom made it; it is not open there (a guessed
    /// number, withdrawn, or spent); or something is already released to it. An offer of another
    /// copy of Loom's cannot be asked from here whether it is open: the release to it is made,
    /// once from this copy, and its adoption refuses what is not. A boxed weave goes there as what
    /// its box holds, into a box of the adopter's.
    bool release(const std::string& name, const AdoptionOffer& offer, Released* out,
                 std::string* why);

    /// As `release`, as a copy: the adopter makes a new instance of the same image and revives it
    /// from the original's state through its own gate, and the original runs on here.
    bool copy(const std::string& name, const AdoptionOffer& offer, Released* out,
              std::string* why);

    /// Take what was released to an offer of this Kernel's, spending the offer. Refused, with
    /// nothing changed on either bus and the release as it was, when: the release is empty; its
    /// offer is another Kernel's, or not open here; either Kernel's bus is dispatching; its giver
    /// is gone, or no longer runs the weave it released as it was then; a weave is loaded here
    /// as its name; one of its roles is held here; or this Kernel's admission policy refuses it
    /// at either stage, as for a load.
    ///
    /// A move hands over the live instance: the image is opened here (the same image already in
    /// the process, its table pointing at the very code the giver's does), the manifest is read
    /// from the instance, and it is mounted at the roles it held under the grant this Kernel's
    /// policy gives. Then it leaves the giver's bus, and the envelopes waiting for it there come
    /// with it in their order, behind what this bus already holds (`WeaveTransfer`). A copy is a
    /// load of the same image under the same name and roles, made with the value the original was
    /// made with and revived from the original's snapshot; the envelopes waiting for the original
    /// are duplicated for it, and the original keeps its own. Either way this bus then publishes
    /// one `loom::Adopted` from the host. On success `released` is left empty.
    LoadResult adopt(Released&& released);

    /// As above, what a Kernel of another copy of Loom released to an offer of this Kernel's, by
    /// the door its `Released` hands out (`Released::between_looms`). What it says crosses as
    /// bytes this Kernel's gate admits, and it is refused in the same cases, and when the door is
    /// of another version. The giver is asked again as it lets go, and one that refuses then keeps
    /// the weave as it was. An envelope that waited for the weave and does not pass this bus's gate
    /// is in `taken_in()`. `loom.kernel.Adopted` names the giver by its copy's mark, a slash and
    /// its identity.
    LoadResult adopt(const ZenHandOver* release);

    /// The most records `given_away` keeps; the oldest goes first.
    static constexpr std::size_t kMaxGivenAwayKept = 16;

    /// What this Kernel did with the envelopes waiting for each weave it gave away, oldest first.
    const std::vector<GivenAway>& given_away() const noexcept { return given_; }

    /// What this Kernel took from another copy of Loom, oldest first; as many as `given_away`.
    const std::vector<TakenIn>& taken_in() const noexcept { return taken_; }

    /// Unload whichever loaded library holds `role` now; false if none, or if the holder is a
    /// native weave. Resolved from the Switchboard's role table, so a role moved by admission
    /// selects its actual holder. The artifact goes, so every role it holds is released for a
    /// successor, not only this one.
    bool unload_role(const std::string& role);

    /// Release `role` from the loaded library that holds it now, which keeps running and keeps
    /// its other roles (`Switchboard::release_role`); false, changing nothing, if none holds it
    /// or the holder is a native weave.
    /// MSG-13; docs/laws/messaging-laws.md
    bool release_role(const std::string& role);

    loom::WeaveId weave_id(const std::string& name) const;

    /// The containment one loaded artifact has now, in one line. A library's is
    /// `containment_note()`. A WebAssembly module's (LOOM_ENABLE_WASM) is its box's, said from
    /// what the box imposes on that instance: the memory and the steps it is held to, the reach
    /// it is refused, its reloads after a trap or its quarantine, and the tier's honest scope
    /// (docs/reference/capabilities.md#the-box-a-weave-built-as-a-webassembly-module). After a
    /// reload it describes the image now running. "not loaded" when this Kernel holds no such
    /// name.
    std::string containment(const std::string& name) const;

    /// Does this Kernel hold an artifact under that name? One coarse bit; `status()` says what
    /// kind. False once released, including when a transaction discarded it.
    bool is_loaded(const std::string& name) const;
    std::vector<std::string> loaded() const;

    /// What kind of thing this artifact is now, derived from the Switchboard. `Dead` outranks
    /// `Sealed`, which outranks `Live`: a dead weave receives nothing whatever its seal.
    ArtifactStatus status(const std::string& name) const;

    /// The roles this artifact's weave holds now, in binding order, asked of the Switchboard, or
    /// none. Not the roles it was loaded under: an admission moves a role, and a release ends
    /// one, with no Kernel call.
    std::vector<std::string> roles_of(const std::string& name) const;

    /// A role's holder, as far as this Kernel can say.
    struct RoleQuery {
        loom::WeaveId holder{}; ///< the kernel-loaded holder, or 0 — see below
        bool accepts = false;   ///< holder declares (shape_name, shape_version) in its accept-set
        std::vector<std::string> roles{}; ///< every role the holder holds now, `role` among them
    };

    /// Whether the holder of `role` accepts a shape, read from the bus's role table and published
    /// accept-set. `holder == 0` means no weave this Kernel loaded holds the role: it is unheld,
    /// or a native weave holds it. A caller that needs to tell those apart asks
    /// `Switchboard::role_holder`.
    RoleQuery query_role(const std::string& role, const std::string& shape_name,
                         std::uint32_t shape_version) const;

    /// A role's holder whoever it is, mounted natively or loaded by this Kernel, as the bus knows
    /// it now: a snapshot, never a reservation. `holder` is invalid when the role is unheld.
    struct HolderFacts {
        loom::ParticipantRef holder{}; ///< the holder, its life and its incarnation
        bool loaded = false;           ///< whether this Kernel loaded the holder
        bool accepts = false;          ///< holder declares (shape_name, shape_version) it accepts
        std::vector<std::string> roles{};  ///< every role the holder holds now
        std::vector<std::shared_ptr<const loom::Schema>> emitted{}; ///< what it declares it emits
    };

    /// The facts of `role`'s holder, read from the bus's role table and published declarations.
    /// Unlike `query_role`, a native holder is answered as the holder it is, and `loaded` says
    /// whether it is one of this Kernel's.
    HolderFacts holder_of(const std::string& role, const std::string& shape_name,
                          std::uint32_t shape_version) const;

    /// A participant as the bus knows it now: its life and incarnation (`who` invalid for an id
    /// the bus never registered), whether it is live, whether this Kernel loaded it, and every
    /// role it holds.
    struct ParticipantFacts {
        loom::ParticipantRef who{};
        bool present = false;
        bool loaded = false;
        std::vector<std::string> roles{};
    };
    ParticipantFacts participant_facts(loom::WeaveId id) const;

    /// Does `id` declare (shape_name, shape_version) in the accept-set the bus published for it?
    /// Read from the bus, never cached, so it cannot differ from what delivery matches; an
    /// unknown id is false. What to do with the answer is the caller's.
    bool accepts(loom::WeaveId id, const std::string& shape_name,
                 std::uint32_t shape_version) const;

private:
    friend class HostAdapter;
    friend class Released; // frees the offer it holds when it goes unadopted
    friend struct detail::Crossing; // answers another copy of Loom for a release

    struct Loaded {
        std::string name;
        /// Shared with the adapter, so the library outlives any code that could still run from
        /// it and closes once.
        std::shared_ptr<LoadedLibrary> lib;
        const ZenWeaveAbi* abi = nullptr;
        /// Non-owning (the Switchboard owns it), and never dangling: nothing destroys the
        /// adapter without erasing this record. The reverse does not hold.
        HostAdapter* adapter = nullptr;
        loom::WeaveId id{};
        /// This artifact's claim on the decoding registry (LIFE-08): its manifest's shapes, held
        /// while it is loaded and released by erasing this record, on every path out.
        loom::SchemaClaimScope schemas;
        /// The grant it was admitted with, which never changes for its life (GATE-05): what a
        /// reload's new image is mounted under.
        Grant grant;
        /// The value it was made with, as admitted: what a reload's new image is made with too.
        std::optional<loom::Value> made_with;
        /// The image it runs, as loaded or last reloaded: what an adopter opens.
        std::string path;
    };

    /// One offer this Kernel made and nothing has adopted yet.
    struct OpenOffer {
        std::string number;
        std::uint64_t reserved_by = 0; ///< the release made to it, or 0
    };

    struct Manifest {
        std::vector<std::shared_ptr<const Schema>> accepted;
        std::shared_ptr<const Schema> state;
        /// The declared claim-set (SENSE-04); empty when none is declared.
        std::vector<std::shared_ptr<const Schema>> claims;
        /// The declared emit-set, claimed through the same wall as the accept-set so a divergent
        /// emitter refuses at load, and registered with the bus for discovery. Vocabulary, never
        /// authority. Empty when none is declared.
        std::vector<std::shared_ptr<const Schema>> emits;
        /// The functions the image provides, each an input and an output shape (MSG-14), claimed
        /// through the same wall. Empty when none is declared, and always for a manifest from
        /// before version 7.
        std::vector<ProvidedShapes> provides;
        /// The manifest's `requests` section, the artifact's CapabilityAsk if it made one: shown
        /// to the admission policy as advice, and consulted by nothing here.
        bool declared_present = false;
        CapabilityAsk declared{};
        /// The claim that keeps these shapes resolvable (LIFE-08), owned by the caller of
        /// `reconstruct`: a candidate refused afterwards takes its vocabulary with it.
        /// docs/laws/lifecycle-laws.md
        loom::SchemaClaimScope schemas;
    };

    Manifest reconstruct(const ZenWeaveAbi* abi, void* instance);

    /// Called from `~HostAdapter` once the instance is destroyed, whoever destroyed it. `who` is
    /// checked against the record's adapter, so a late destructor never reaps a namesake that
    /// reused the name.
    void adapter_destroyed(const std::string& name, const HostAdapter* who) noexcept;

    /// Drop the record for `name`, detaching its adapter first. Idempotent; releases this
    /// Kernel's share of the library, which closes it unless an adapter still holds one.
    void forget(const std::string& name) noexcept;

    /// Is this id one of ours: loaded by this Kernel rather than native?
    const Loaded* record_for(loom::WeaveId id) const;

    /// The one loading machine. `explicit_grant == nullptr` asks the installed policy at both
    /// stages; non-null is the host's grant and the policy is not consulted.
    LoadResult load_impl(const std::string& name, const std::string& path,
                         const std::vector<std::string>& roles, AdmissionKind kind,
                         const Grant* explicit_grant, const Creation& creation);

    /// `load_impl` plus the seal.
    LoadResult candidate_impl(const std::string& name, const std::string& path,
                              loom::WeaveId coordinator, const Grant* explicit_grant,
                              const Creation& creation);

    /// Put the admission question to the installed policy, in one place for all three doors.
    /// True when admitted; on a refusal `*why` gets the sentence to report. `build` is the
    /// operation's one identity, shared by its two stages and read only if the policy asks.
    bool ask_admission(AdmissionStage stage, AdmissionKind kind, const std::string& name,
                       const std::string& path, const std::vector<std::string>& roles,
                       const BuildIdentity& build, const CapabilityAsk* declared,
                       Grant* granted, std::string* why) const;

    loom::Switchboard& bus_;
    /// The decoding registry: the loaded artifacts' manifests, against which a manifest's nested
    /// references are resolved and a library's emitted bytes decoded. It compares content, but
    /// the one agreement wall every participant registers into is the Switchboard's; native
    /// weaves never enter this one, and it decides nothing about authority.
    loom::Registry registry_;
    std::map<std::string, Loaded> libs_;
    /// The host's decision procedure; never null, and `admit_nothing()` until a host installs one.
    AdmissionPolicy admit_;

    /// The open offer in `offers` whose number is `number`, compared without an early exit that
    /// would say how much of a guess was right; null for none.
    static OpenOffer* open_offer(std::vector<OpenOffer>& offers, const std::string& number);
    /// `release` and `copy`, one machine for both.
    bool release_as(ReleaseKind kind, const std::string& name, const AdoptionOffer& offer,
                    Released* out, std::string* why);
    /// `adopt`'s two kinds, once every refusal both share has been asked.
    LoadResult adopt_move(Kernel& giver, const std::string& name,
                          const std::vector<std::string>& roles);
    LoadResult adopt_copy(Kernel& giver, const std::string& name,
                          const std::vector<std::string>& roles);
    /// What another Kernel runs: a library's instance and the table it is run by, or, for a box of
    /// another copy of Loom, what the box holds.
    struct Running {
        const ZenWeaveAbi* abi = nullptr;
        void* instance = nullptr;
        const detail::HandOverBox* box = nullptr;
        std::string* memory = nullptr;
    };
    /// Mount here what another Kernel runs, its image opened by this Kernel. A library's instance
    /// stays its giver's until `settle`; an error says what refused it, with nothing left behind
    /// here. `made` reads the value it was made with once the image is open.
    using ReadMaking = std::function<bool(const LoadedLibrary&, const ZenWeaveAbi*,
                                          std::optional<loom::Value>&, std::string&)>;
    LoadResult mount_running(const std::string& name, const std::vector<std::string>& roles,
                             const std::string& path, const Running& running,
                             const ReadMaking& made, HostAdapter*& mounted);
    /// The instance is this Kernel's from here: its giver let it go.
    void settle(const std::string& name, loom::WeaveId id, HostAdapter& mounted);
    /// What each kind of an adoption from another copy does, once the door is open.
    LoadResult move_between(const ZenHandOver& door, const std::string& number,
                            const detail::HandOverRelease& said, const ZenRunningWeave& running,
                            std::string& waiting);
    LoadResult copy_between(const ZenHandOver& door, const std::string& number,
                            const detail::HandOverRelease& said, std::string& waiting);
    /// Deliver to `id` what the giver's copy wrote; what the gate refuses is returned in words.
    std::vector<std::string> deliver_from_bytes(loom::WeaveId id, const std::string& waiting);
    /// Keep one record of what a hand-over did with the giver's envelopes.
    void note_given(GivenAway given);

    const std::uint64_t identity_;
    /// Read and changed only under the process's one lock for offers, since a giver on another
    /// Kernel reserves one (kernel.cpp).
    std::vector<OpenOffer> offers_;
    std::vector<GivenAway> given_;
    std::vector<TakenIn> taken_;
};

} // namespace loom

#endif // ZEN_KERNEL_KERNEL_HPP
