// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The kernel's WebAssembly backend: wasm_box.hpp says what it is. One Wasmtime engine and one
// linker serve the whole process; a module is compiled once per content and shared; each
// instance of a weave owns one store, and is driven through `box_abi()`, whose slots forward into
// the module's `zw_*` exports. The module reaches the host through its `zen_host.*` imports,
// which call the host table of the delivery in progress; outside a delivery every door refuses.
// docs/reference/kernel.md#a-weave-built-as-a-webassembly-module

#include "wasm_box.hpp"

#include "detail/sha256.hpp"

#include <zen/kernel/descriptor.hpp>
#include <zen/serialize.hpp>
#include <zen/switchboard/switchboard.hpp> // lifecycle_policy_schema

#include <wasmtime.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <exception>
#include <fstream>
#include <limits>
#include <mutex>
#include <new>
#include <string_view>
#include <utility>
#include <vector>

namespace loom::detail {

namespace {

using Clock = std::chrono::steady_clock;

// ---- words the box did not choose ---------------------------------------------------------------

/// Bytes a module or the runtime chose, as part of one line a host can print: printable ASCII as
/// it is, a backslash doubled, a line feed as `\n`, every other byte as `\xNN`. At most
/// `kBoxLogBytes` of them are said, and the rest counted, so no such line ends early, starts
/// another, steers a terminal, or runs on.
std::string plain(std::string_view bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    const std::size_t said = std::min(bytes.size(), kBoxLogBytes);
    std::string out;
    out.reserve(said);
    for (std::size_t i = 0; i < said; ++i) {
        const auto c = static_cast<unsigned char>(bytes[i]);
        if (c == '\\') {
            out += "\\\\";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c >= 0x20 && c < 0x7f) {
            out += static_cast<char>(c);
        } else {
            out += "\\x";
            out += kHex[c >> 4];
            out += kHex[c & 0x0f];
        }
    }
    if (said < bytes.size()) {
        out += " [" + std::to_string(bytes.size() - said) + " bytes more]";
    }
    return out;
}

/// The runtime's words for an error or a trap, through `plain`, the cause first. Wasmtime says
/// the module's call stack before the cause, and names each frame from the module's own bytes:
/// in that order a deep stack, or a long name, would push the cause past what `plain` keeps.
std::string runtime_words(std::string_view said) {
    while (!said.empty() && (said.back() == '\0' || said.back() == '\n')) {
        said.remove_suffix(1);
    }
    // The last such line is the runtime's own: a frame's name can only come before it.
    static constexpr std::string_view kCause = "\nCaused by:\n";
    const std::size_t at = said.rfind(kCause);
    if (at == std::string_view::npos) {
        return plain(said);
    }
    std::string_view cause = said.substr(at + kCause.size());
    cause.remove_prefix(std::min(cause.find_first_not_of(' '), cause.size()));
    return plain(std::string(cause) + "; " + std::string(said.substr(0, at)));
}

std::string error_text(wasmtime_error_t* e) {
    wasm_byte_vec_t m;
    wasmtime_error_message(e, &m);
    std::string s = runtime_words(std::string_view(m.data, m.size));
    wasm_byte_vec_delete(&m);
    wasmtime_error_delete(e);
    return s;
}

std::string trap_text(wasm_trap_t* t) {
    wasm_byte_vec_t m;
    wasm_trap_message(t, &m);
    std::string s = runtime_words(std::string_view(m.data, m.size));
    wasm_byte_vec_delete(&m);
    wasm_trap_delete(t);
    return s;
}

wasm_trap_t* trap(const std::string& words) { return wasmtime_trap_new(words.data(), words.size()); }

wasmtime_val_t i32v(std::int32_t v) {
    wasmtime_val_t x;
    x.kind = WASMTIME_I32;
    x.of.i32 = v;
    return x;
}

wasmtime_val_t i64v(std::int64_t v) {
    wasmtime_val_t x;
    x.kind = WASMTIME_I64;
    x.of.i64 = v;
    return x;
}

// ---- the counts ---------------------------------------------------------------------------------

std::mutex& counts_lock() {
    static std::mutex m;
    return m;
}

BoxCounts& counts() {
    static BoxCounts c;
    return c;
}

void count(std::uint64_t BoxCounts::*field) {
    const std::lock_guard<std::mutex> hold(counts_lock());
    ++(counts().*field);
}

// ---- the engine and the linker, one of each -----------------------------------------------------

void define_imports(wasmtime_linker_t* linker, std::string& error);

/// The modules compiled most recently, by the SHA-256 of their bytes. An image holds its module
/// for as long as it is open; this list holds the last `kBoxModulesKept` beyond that.
struct Kept {
    std::string digest;
    std::shared_ptr<BoxModule> module;
};

struct Engine {
    wasm_engine_t* engine = nullptr;
    wasmtime_linker_t* linker = nullptr;
    std::string error;
    std::deque<Kept> kept;
};

/// The engine of this copy of Loom, and how many hold it (`EngineHeld`). Made when a module is
/// opened and there is none, and torn down by `box_rest` alone: a store or module still held when
/// the process ends would otherwise outlive the engine that made it.
struct TheEngine {
    std::mutex lock;
    Engine* made = nullptr;
    int held = 0;
};

/// Never destroyed, and holding no memory of its own once the engine is gone.
TheEngine& the_engine() {
    alignas(TheEngine) static unsigned char room[sizeof(TheEngine)];
    static TheEngine* const the = new (room) TheEngine;
    return *the;
}

Engine* make_engine() {
    auto* made = new Engine;
    wasm_config_t* cfg = wasm_config_new();
    wasmtime_config_consume_fuel_set(cfg, true);
    wasmtime_config_wasm_exceptions_set(cfg, true);
    wasmtime_config_max_wasm_stack_set(cfg, std::size_t{512} * 1024);
    // Explicit checks rather than signal handlers: the host's process keeps its own handlers
    // (a crash reporter, a test runner, a sanitizer), and nothing here installs one.
    wasmtime_config_signals_based_traps_set(cfg, false);
    made->engine = wasm_engine_new_with_config(cfg);
    made->linker = wasmtime_linker_new(made->engine);
    define_imports(made->linker, made->error);
    return made;
}

/// The engine, for as long as this lives: a module holds one, and so does the opening of one.
class EngineHeld {
public:
    EngineHeld() {
        TheEngine& the = the_engine();
        const std::lock_guard<std::mutex> hold(the.lock);
        if (the.made == nullptr) {
            the.made = make_engine();
        }
        ++the.held;
        engine_ = the.made;
    }
    ~EngineHeld() {
        TheEngine& the = the_engine();
        const std::lock_guard<std::mutex> hold(the.lock);
        --the.held;
    }
    EngineHeld(const EngineHeld&) = delete;
    EngineHeld& operator=(const EngineHeld&) = delete;
    Engine* operator->() const noexcept { return engine_; }

private:
    Engine* engine_ = nullptr;
};

} // namespace

// ---- a compiled module --------------------------------------------------------------------------

class BoxModule {
public:
    explicit BoxModule(wasmtime_module_t* module) : module_(module) {}
    /// The ABI version the module's weave was built against, read when it was opened.
    std::uint32_t version = 0;
    std::string digest; ///< the SHA-256 of its bytes
    /// What it keeps from one entry to the next beside its memory, in words; empty for a module
    /// as wasm32 toolchains build them.
    std::string beside_memory;
    ~BoxModule() { wasmtime_module_delete(module_); }
    BoxModule(const BoxModule&) = delete;
    BoxModule& operator=(const BoxModule&) = delete;

    wasmtime_module_t* get() const noexcept { return module_; }
    const EngineHeld& runtime() const noexcept { return runtime_; }

private:
    EngineHeld runtime_; ///< let go after the module, which is of it
    wasmtime_module_t* module_;
};

namespace {

std::shared_ptr<BoxModule> find_kept(const EngineHeld& runtime, const std::string& digest) {
    const std::lock_guard<std::mutex> hold(the_engine().lock);
    auto& k = runtime->kept;
    for (auto it = k.begin(); it != k.end(); ++it) {
        if (it->digest == digest) {
            Kept found = std::move(*it);
            k.erase(it);
            k.push_front(found);
            return found.module;
        }
    }
    return nullptr;
}

void keep(const EngineHeld& runtime, const std::string& digest,
          std::shared_ptr<BoxModule> module) {
    std::deque<Kept> gone; // let go after the lock, which the end of a module takes
    const std::lock_guard<std::mutex> hold(the_engine().lock);
    auto& k = runtime->kept;
    k.push_front(Kept{digest, std::move(module)});
    while (k.size() > kBoxModulesKept) {
        gone.push_back(std::move(k.back()));
        k.pop_back();
    }
}

// ---- one instance -------------------------------------------------------------------------------

/// The exports a module must carry, beside its memory: the weave's descriptor, flattened by the
/// module glue (cmake/loom-wasm-glue.cpp).
struct Exports {
    wasmtime_func_t initialize{}, abi_version{}, alloc{}, free{}, create{}, destroy{}, describe{},
        snapshot{}, policy{}, revive{}, handle{}, claim_published{}, sink_deliver{}, manifest_version{},
        describe_creation{}, create_with{}, provide{};
    /// Whether the module exports the two creation doors (ABI 14 on).
    bool creation = false;
    /// Whether the module exports the provide door (ABI 17 on).
    bool provides = false;
};

struct Box {
    std::shared_ptr<BoxModule> module;
    wasmtime_store_t* store = nullptr;
    wasmtime_context_t* cx = nullptr;
    wasmtime_instance_t instance{};
    wasmtime_memory_t memory{};
    Exports fn;
    /// The weave instance, an address in the module's memory.
    std::int32_t weave = 0;
    /// Whether its grant gives it the time (`Grant::with_time`), read at mount: else its
    /// deliveries carry no turn's time, as the box withholds every clock.
    bool knows_time = false;
    /// The doors of the delivery in progress, and null outside one.
    const ZenHostApi* host = nullptr;
    /// The host sink `zen_host.sink_write` hands bytes to while a slot writes (handle 0), and the
    /// one a provided function's words go to (handle 1).
    ZenByteSink sink{};
    ZenByteSink words{};
    /// The linear memory the store may grow to; negative is wasm32's own ceiling.
    std::int64_t memory_limit = kBoxDefaultMemoryBytes;
    /// Whether `memory_limit` is the box's default, the grant having named no memory.
    bool memory_default = true;
    /// The weave's state after its last completed entry, held by the host for a revival.
    std::string last_good;
    bool have_good = false;
    /// The weave's own reload budget (`LifecyclePolicy::max_reloads`), and what it has spent.
    std::int64_t max_reloads = 0;
    std::int64_t reloads = 0;
    bool quarantined = false;
    std::string last_trap;
    /// The exports a module being judged lacks, refused once its version is read, and the
    /// creation doors it lacks, refused only for a module built after they were appended.
    std::string missing;
    std::string missing_creation;
    /// The value the weave was made with, the bytes the host admitted; a remaking uses it again.
    std::string made_with;
    bool made = false;
    /// Whether the weave's policy names more reloads than a box gives (`kBoxMaxReloads`).
    bool reloads_capped = false;
    /// What the module wrote to its standard output and error in this entry, and what was dropped.
    std::string log;
    std::size_t log_dropped = 0;
    /// When this entry's time ends (`kBoxEntryMilliseconds`), read at every import.
    Clock::time_point deadline = Clock::time_point::max();
    /// The bytes this entry has written to the host's sinks, held to `held_bound`.
    std::uint64_t sunk = 0;
};

Box* box_of(wasmtime_caller_t* caller) {
    return static_cast<Box*>(wasmtime_context_get_data(wasmtime_caller_context(caller)));
}

/// Call an export; a trap or an error is false, with its words in `why`.
bool call(wasmtime_context_t* cx, const wasmtime_func_t& f, const wasmtime_val_t* args,
          std::size_t nargs, wasmtime_val_t* results, std::size_t nresults, std::string& why) {
    wasm_trap_t* t = nullptr;
    if (wasmtime_error_t* err = wasmtime_func_call(cx, &f, args, nargs, results, nresults, &t)) {
        why = error_text(err);
        return false;
    }
    if (t != nullptr) {
        why = trap_text(t);
        return false;
    }
    return true;
}

/// A span of the module's memory, checked against its current size before a byte is touched.
bool span(wasmtime_context_t* cx, const wasmtime_memory_t& mem, std::uint32_t offset,
          std::uint32_t length, std::uint8_t** out) {
    const std::size_t size = wasmtime_memory_data_size(cx, &mem);
    if (static_cast<std::uint64_t>(offset) + length > size) {
        return false;
    }
    *out = wasmtime_memory_data(cx, &mem) + offset;
    return true;
}

/// A NUL-terminated name in the module's memory, at most `kBoxMaxNameBytes` long.
bool name_at(wasmtime_context_t* cx, const wasmtime_memory_t& mem, std::uint32_t offset,
             std::string& out) {
    const std::size_t size = wasmtime_memory_data_size(cx, &mem);
    const std::uint8_t* base = wasmtime_memory_data(cx, &mem);
    for (std::size_t i = offset; i < size && i - offset <= kBoxMaxNameBytes; ++i) {
        if (base[i] == 0) {
            out.assign(reinterpret_cast<const char*>(base + offset), i - offset);
            return true;
        }
    }
    return false;
}

/// The most the host holds of one entry's writes to its sinks, and of one reading for the
/// module: the box's own memory bound, which is wasm32's ceiling when the grant lifts it. A
/// module holds every byte it writes or is handed inside that memory, so no weave that writes
/// each value once reaches this.
std::uint64_t held_bound(const Box& b) {
    return b.memory_limit < 0 ? std::uint64_t{1} << 32
                              : static_cast<std::uint64_t>(b.memory_limit);
}

/// Start an entry: its steps, its time, and nothing yet written to the host's sinks.
void begin_entry(Box& b) {
    (void)wasmtime_context_set_fuel(b.cx, kBoxStepsPerEntry);
    b.deadline = Clock::now() + std::chrono::milliseconds(kBoxEntryMilliseconds);
    b.sunk = 0;
}

/// What a boxed weave's entry lends the function it calls: the steps it has left, and its own
/// deadline. The function's store runs on them, and `steps` comes back as what it left.
struct Lent {
    std::uint64_t steps;
    Clock::time_point deadline;
};

/// The loan of the call a box's `call` door has in progress on this thread, and null outside
/// one: how `box_provide` learns that its caller is a boxed weave's entry.
thread_local Lent* lent_now = nullptr;

struct Lending {
    Lent* const outer = lent_now;
    explicit Lending(Lent& lent) noexcept { lent_now = &lent; }
    ~Lending() { lent_now = outer; }
    Lending(const Lending&) = delete;
    Lending& operator=(const Lending&) = delete;
};

/// Host bytes copied into fresh module memory from the module's own allocator; 0 on failure.
std::int32_t copy_in(Box& b, const std::uint8_t* data, std::size_t len, std::string& why) {
    if (len > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) {
        why = "the box cannot hold " + std::to_string(len) + " bytes";
        return 0;
    }
    wasmtime_val_t a = i32v(static_cast<std::int32_t>(len));
    wasmtime_val_t r;
    if (!call(b.cx, b.fn.alloc, &a, 1, &r, 1, why)) {
        return 0;
    }
    std::uint8_t* p = nullptr;
    if (r.of.i32 == 0 || !span(b.cx, b.memory, static_cast<std::uint32_t>(r.of.i32),
                               static_cast<std::uint32_t>(len), &p)) {
        why = "the module could not hold " + std::to_string(len) + " bytes";
        return 0;
    }
    if (len > 0) {
        std::memcpy(p, data, len);
    }
    return r.of.i32;
}

void free_in(Box& b, std::int32_t p) {
    std::string why;
    wasmtime_val_t a = i32v(p);
    (void)call(b.cx, b.fn.free, &a, 1, nullptr, 0, why);
}

// ---- the imports: the host's doors --------------------------------------------------------------

#define BOX_CB(name)                                                                               \
    wasm_trap_t* name(void*, wasmtime_caller_t* caller, const wasmtime_val_t* args,               \
                      std::size_t nargs, wasmtime_val_t* results, std::size_t nresults)
#define BOX_UNUSED (void)args, (void)nargs, (void)results, (void)nresults

std::uint32_t u32(const wasmtime_val_t* args, std::size_t i) {
    return static_cast<std::uint32_t>(args[i].of.i32);
}
std::uint64_t u64(const wasmtime_val_t* args, std::size_t i) {
    return static_cast<std::uint64_t>(args[i].of.i64);
}

wasm_trap_t* answer(wasmtime_val_t* results, ZenStatus status) {
    results[0] = i32v(status);
    return nullptr;
}

/// One door call's view of the module: the box, its context, and the checks a door makes on
/// what the module names. Every failed check is a trap, never a read past the memory.
struct Door {
    Box& b;
    wasmtime_context_t* cx;
    explicit Door(wasmtime_caller_t* caller)
        : b(*box_of(caller)), cx(wasmtime_caller_context(caller)) {}

    /// A door exists only while a delivery is in progress, and only if the host table reaches
    /// and fills it.
    template <class Slot>
    bool open(Slot ZenHostApi::*slot) const {
        if (b.host == nullptr) {
            return false;
        }
        const auto* base = reinterpret_cast<const unsigned char*>(b.host);
        const auto* at = reinterpret_cast<const unsigned char*>(&(b.host->*slot));
        return static_cast<std::size_t>(at - base) + sizeof(Slot) <= b.host->size &&
               b.host->*slot != nullptr;
    }
    bool bytes(std::uint32_t ptr, std::uint32_t len, const std::uint8_t** out) const {
        std::uint8_t* p = nullptr;
        if (!span(cx, b.memory, ptr, len, &p)) {
            return false;
        }
        *out = p;
        return true;
    }
    /// An out-parameter: 0 is no out-parameter, anything else must hold eight bytes.
    bool out64(std::uint32_t ptr, std::uint8_t** out) const {
        *out = nullptr;
        return ptr == 0 || span(cx, b.memory, ptr, 8, out);
    }
};

void write64(std::uint8_t* at, std::uint64_t v) {
    if (at != nullptr) {
        std::memcpy(at, &v, 8);
    }
}

wasm_trap_t* outside_bytes() { return trap("the module named bytes outside its memory"); }
wasm_trap_t* outside_name() {
    return trap("the module named a name outside its memory, or longer than the box takes");
}
wasm_trap_t* outside_out() { return trap("the module named an out-parameter outside its memory"); }

BOX_CB(zh_sink_write) {
    BOX_UNUSED;
    Door d(caller);
    const std::uint8_t* p = nullptr;
    const std::uint32_t len = u32(args, 2);
    if (!d.bytes(u32(args, 1), len, &p)) {
        return outside_bytes();
    }
    // The answer's sink (0) or the words' (1); any other handle, or one with no sink behind it
    // in this entry, copies nothing.
    const std::uint32_t handle = u32(args, 0);
    const ZenByteSink to = handle == 0 ? d.b.sink : handle == 1 ? d.b.words : ZenByteSink{};
    if (to.write == nullptr) {
        return nullptr;
    }
    // Judged before a byte is copied: each write names a span inside the module's memory, and
    // only their sum over the entry can pass what the host will hold.
    const std::uint64_t bound = held_bound(d.b);
    if (len > bound - std::min(bound, d.b.sunk)) {
        return trap("the module wrote more to the host's sinks in one entry than the host holds (" +
                    std::to_string(bound) + " bytes)");
    }
    d.b.sunk += len;
    to.write(to.ctx, p, len); // the host's sink copies at once
    return nullptr;
}

BOX_CB(zh_send) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::send)) {
        return answer(results, ZEN_ERR_REFUSED);
    }
    const std::uint8_t* p = nullptr;
    std::uint8_t* attempt_at = nullptr;
    if (!d.bytes(u32(args, 3), u32(args, 4), &p)) {
        return outside_bytes();
    }
    if (!d.out64(u32(args, 5), &attempt_at)) {
        return outside_out();
    }
    std::uint64_t attempt = 0;
    const ZenStatus st = d.b.host->send(d.b.host->ctx, u64(args, 0), u64(args, 1), u64(args, 2), p,
                                        u32(args, 4), attempt_at != nullptr ? &attempt : nullptr);
    write64(attempt_at, attempt);
    return answer(results, st);
}

BOX_CB(zh_publish) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::publish)) {
        return answer(results, ZEN_ERR_REFUSED);
    }
    const std::uint8_t* p = nullptr;
    if (!d.bytes(u32(args, 2), u32(args, 3), &p)) {
        return outside_bytes();
    }
    return answer(results,
                  d.b.host->publish(d.b.host->ctx, u64(args, 0), u64(args, 1), p, u32(args, 3)));
}

BOX_CB(zh_send_to_role) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::send_to_role)) {
        return answer(results, ZEN_ERR_REFUSED);
    }
    std::string role;
    const std::uint8_t* p = nullptr;
    std::uint8_t* attempt_at = nullptr;
    if (!name_at(d.cx, d.b.memory, u32(args, 0), role)) {
        return outside_name();
    }
    if (!d.bytes(u32(args, 3), u32(args, 4), &p)) {
        return outside_bytes();
    }
    if (!d.out64(u32(args, 5), &attempt_at)) {
        return outside_out();
    }
    std::uint64_t attempt = 0;
    const ZenStatus st =
        d.b.host->send_to_role(d.b.host->ctx, role.c_str(), u64(args, 1), u64(args, 2), p,
                               u32(args, 4), attempt_at != nullptr ? &attempt : nullptr);
    write64(attempt_at, attempt);
    return answer(results, st);
}

BOX_CB(zh_defer_answer) {
    BOX_UNUSED;
    Door d(caller);
    std::uint64_t token = 0;
    if (d.open(&ZenHostApi::defer_answer)) {
        token = d.b.host->defer_answer(d.b.host->ctx);
    }
    results[0] = i64v(static_cast<std::int64_t>(token));
    return nullptr;
}

BOX_CB(zh_answer_deferred) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::answer_deferred)) {
        return answer(results, ZEN_ERR_REFUSED);
    }
    const std::uint8_t* p = nullptr;
    if (!d.bytes(u32(args, 1), u32(args, 2), &p)) {
        return outside_bytes();
    }
    return answer(results,
                  d.b.host->answer_deferred(d.b.host->ctx, u64(args, 0), p, u32(args, 2)));
}

BOX_CB(zh_release_deferred) {
    BOX_UNUSED;
    Door d(caller);
    if (d.open(&ZenHostApi::release_deferred)) {
        d.b.host->release_deferred(d.b.host->ctx, u64(args, 0));
    }
    return nullptr;
}

BOX_CB(zh_answer) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::answer)) {
        return answer(results, ZEN_ERR_REFUSED);
    }
    const std::uint8_t* p = nullptr;
    if (!d.bytes(u32(args, 0), u32(args, 1), &p)) {
        return outside_bytes();
    }
    return answer(results, d.b.host->answer(d.b.host->ctx, p, u32(args, 1)));
}

BOX_CB(zh_role_send) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::role_send)) {
        return answer(results, ZEN_ERR_REFUSED);
    }
    std::string as;
    const std::uint8_t* p = nullptr;
    std::uint8_t* attempt_at = nullptr;
    if (!name_at(d.cx, d.b.memory, u32(args, 0), as)) {
        return outside_name();
    }
    if (!d.bytes(u32(args, 4), u32(args, 5), &p)) {
        return outside_bytes();
    }
    if (!d.out64(u32(args, 6), &attempt_at)) {
        return outside_out();
    }
    std::uint64_t attempt = 0;
    const ZenStatus st = d.b.host->role_send(d.b.host->ctx, as.c_str(), u64(args, 1),
                                               u64(args, 2), u64(args, 3), p, u32(args, 5),
                                               attempt_at != nullptr ? &attempt : nullptr);
    write64(attempt_at, attempt);
    return answer(results, st);
}

BOX_CB(zh_role_send_to_role) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::role_send_to_role)) {
        return answer(results, ZEN_ERR_REFUSED);
    }
    std::string as;
    std::string to;
    const std::uint8_t* p = nullptr;
    std::uint8_t* attempt_at = nullptr;
    if (!name_at(d.cx, d.b.memory, u32(args, 0), as) ||
        !name_at(d.cx, d.b.memory, u32(args, 1), to)) {
        return outside_name();
    }
    if (!d.bytes(u32(args, 4), u32(args, 5), &p)) {
        return outside_bytes();
    }
    if (!d.out64(u32(args, 6), &attempt_at)) {
        return outside_out();
    }
    std::uint64_t attempt = 0;
    const ZenStatus st = d.b.host->role_send_to_role(
        d.b.host->ctx, as.c_str(), to.c_str(), u64(args, 2), u64(args, 3), p, u32(args, 5),
        attempt_at != nullptr ? &attempt : nullptr);
    write64(attempt_at, attempt);
    return answer(results, st);
}

// An ask (ANS-08): a role pointer of 0 is NULL, personal speech for `as_role` and a directed ask
// for `to_role`; any other is a name inside the module, as the role doors read theirs.
BOX_CB(zh_ask) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::ask)) {
        return answer(results, ZEN_ERR_REFUSED);
    }
    const bool authored = u32(args, 0) != 0;
    const bool to_role = u32(args, 2) != 0;
    std::string as;
    std::string to;
    const std::uint8_t* p = nullptr;
    std::uint8_t* attempt_at = nullptr;
    if ((authored && !name_at(d.cx, d.b.memory, u32(args, 0), as)) ||
        (to_role && !name_at(d.cx, d.b.memory, u32(args, 2), to))) {
        return outside_name();
    }
    if (!d.bytes(u32(args, 5), u32(args, 6), &p)) {
        return outside_bytes();
    }
    if (!d.out64(u32(args, 7), &attempt_at)) {
        return outside_out();
    }
    std::uint64_t attempt = 0;
    const ZenStatus st = d.b.host->ask(d.b.host->ctx, authored ? as.c_str() : nullptr,
                                       u64(args, 1), to_role ? to.c_str() : nullptr,
                                       u64(args, 3), u64(args, 4), p, u32(args, 6),
                                       attempt_at != nullptr ? &attempt : nullptr);
    write64(attempt_at, attempt);
    return answer(results, st);
}

BOX_CB(zh_role_publish) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::role_publish)) {
        return answer(results, ZEN_ERR_REFUSED);
    }
    std::string as;
    const std::uint8_t* p = nullptr;
    std::uint8_t* recipients_at = nullptr;
    if (!name_at(d.cx, d.b.memory, u32(args, 0), as)) {
        return outside_name();
    }
    if (!d.bytes(u32(args, 3), u32(args, 4), &p)) {
        return outside_bytes();
    }
    if (!d.out64(u32(args, 5), &recipients_at)) {
        return outside_out();
    }
    std::uint64_t recipients = 0;
    const ZenStatus st = d.b.host->role_publish(d.b.host->ctx, as.c_str(), u64(args, 1),
                                                  u64(args, 2), p, u32(args, 4),
                                                  recipients_at != nullptr ? &recipients : nullptr);
    write64(recipients_at, recipients);
    return answer(results, st);
}

BOX_CB(zh_sense_claim) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::sense_claim)) {
        return answer(results, ZEN_ERR_REFUSED);
    }
    const std::uint8_t* p = nullptr;
    std::uint8_t* revision_at = nullptr;
    if (!d.bytes(u32(args, 0), u32(args, 1), &p)) {
        return outside_bytes();
    }
    if (!d.out64(u32(args, 2), &revision_at)) {
        return outside_out();
    }
    std::uint64_t revision = 0;
    const ZenStatus st = d.b.host->sense_claim(d.b.host->ctx, p, u32(args, 1),
                                               revision_at != nullptr ? &revision : nullptr);
    write64(revision_at, revision);
    return answer(results, st);
}

BOX_CB(zh_sense_role_claim) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::sense_role_claim)) {
        return answer(results, ZEN_ERR_REFUSED);
    }
    std::string as;
    const std::uint8_t* p = nullptr;
    std::uint8_t* revision_at = nullptr;
    if (!name_at(d.cx, d.b.memory, u32(args, 0), as)) {
        return outside_name();
    }
    if (!d.bytes(u32(args, 1), u32(args, 2), &p)) {
        return outside_bytes();
    }
    if (!d.out64(u32(args, 3), &revision_at)) {
        return outside_out();
    }
    std::uint64_t revision = 0;
    const ZenStatus st = d.b.host->sense_role_claim(d.b.host->ctx, as.c_str(), p, u32(args, 2),
                                                      revision_at != nullptr ? &revision : nullptr);
    write64(revision_at, revision);
    return answer(results, st);
}

/// A reading the host wrote: kept host-side, then handed into the module's own sink. `room` is
/// the most of it the host keeps, the module's own memory bound (`held_bound`): a longer one
/// could never be handed in, so the bytes past it are not copied and `over` says so.
struct Held {
    std::uint64_t room;
    std::string bytes;
    bool written = false;
    bool over = false;
    explicit Held(const Box& reader) : room(held_bound(reader)) {}
};

void held_write(void* ctx, const std::uint8_t* data, std::size_t len) {
    auto* h = static_cast<Held*>(ctx);
    h->written = true;
    if (h->over || len > h->room - h->bytes.size()) {
        h->over = true;
        return;
    }
    h->bytes.append(reinterpret_cast<const char*>(data), len);
}

/// Each written reading into the library's sink (0 the value, 1 the role) through
/// `zw_sink_deliver`, while the observe import is still on the stack; then the authorship.
/// "Never written" stays distinct from "written empty", so a personal claim reads as personal.
wasm_trap_t* deliver_reading(Box& b, std::uint32_t by_ptr, const ZenSenseBy& by, Held (&held)[2]) {
    for (std::int32_t h = 0; h < 2; ++h) {
        const Held& one = held[h];
        if (!one.written) {
            continue;
        }
        if (one.over) {
            return trap("a reading is larger than the module may hold (" +
                        std::to_string(one.room) + " bytes)");
        }
        std::string why;
        const std::int32_t p = copy_in(
            b, reinterpret_cast<const std::uint8_t*>(one.bytes.data()), one.bytes.size(), why);
        if (p == 0) {
            return trap("a reading could not be handed to the module: " + why);
        }
        wasmtime_val_t a[3] = {i32v(h), i32v(p), i32v(static_cast<std::int32_t>(one.bytes.size()))};
        if (!call(b.cx, b.fn.sink_deliver, a, 3, nullptr, 0, why)) {
            return trap("the module's reading sink failed: " + why);
        }
        free_in(b, p);
    }
    if (by_ptr != 0) {
        // The module's own struct says its size: the host writes no further than it reaches.
        static_assert(sizeof(ZenSenseBy) == 48, "ZenSenseBy has one layout on wasm32 and the host");
        std::uint8_t* at = nullptr;
        std::uint32_t size = 0;
        if (!span(b.cx, b.memory, by_ptr, sizeof(size), &at)) {
            return trap("the module named a reading's authorship outside its memory");
        }
        std::memcpy(&size, at, sizeof(size));
        const std::uint32_t reach =
            size < sizeof(ZenSenseBy) ? size : static_cast<std::uint32_t>(sizeof(ZenSenseBy));
        if (!span(b.cx, b.memory, by_ptr, reach, &at)) {
            return trap("the module named a reading's authorship outside its memory");
        }
        ZenSenseBy full = by;
        full.size = size;
        std::memcpy(at, &full, reach);
    }
    return nullptr;
}

BOX_CB(zh_sense_observe) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::sense_observe)) {
        return answer(results, ZEN_ERR_REFUSED);
    }
    std::string shape;
    if (!name_at(d.cx, d.b.memory, u32(args, 1), shape)) {
        return outside_name();
    }
    Held held[2] = {Held(d.b), Held(d.b)};
    ZenSenseBy by{};
    by.size = sizeof(ZenSenseBy); // the host fills it whole; the module's own size is read after
    const ZenStatus st = d.b.host->sense_observe(d.b.host->ctx, u64(args, 0), shape.c_str(),
                                                 u32(args, 2), ZenByteSink{&held[0], &held_write},
                                                 ZenByteSink{&held[1], &held_write}, &by);
    if (wasm_trap_t* t = deliver_reading(d.b, u32(args, 3), by, held)) {
        return t;
    }
    return answer(results, st);
}

BOX_CB(zh_sense_observe_role) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::sense_observe_role)) {
        return answer(results, ZEN_ERR_REFUSED);
    }
    std::string role;
    std::string shape;
    if (!name_at(d.cx, d.b.memory, u32(args, 0), role) ||
        !name_at(d.cx, d.b.memory, u32(args, 1), shape)) {
        return outside_name();
    }
    Held held[2] = {Held(d.b), Held(d.b)};
    ZenSenseBy by{};
    by.size = sizeof(ZenSenseBy); // the host fills it whole; the module's own size is read after
    const ZenStatus st = d.b.host->sense_observe_role(
        d.b.host->ctx, role.c_str(), shape.c_str(), u32(args, 2),
        ZenByteSink{&held[0], &held_write}, ZenByteSink{&held[1], &held_write}, &by);
    if (wasm_trap_t* t = deliver_reading(d.b, u32(args, 3), by, held)) {
        return t;
    }
    return answer(results, st);
}

/// A call (MSG-14): the answer (0) and the words (1) are written back into the module's own sinks
/// through `zw_sink_deliver` while the import is on the stack, as a reading is. No door, outside a
/// delivery or in a function's store, is `NotOffered`. A boxed function runs on what this entry
/// has left of its steps and its time (`Lent`), so an entry and the functions it calls together
/// cost the host one entry.
BOX_CB(zh_call) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::call)) {
        return answer(results, ZEN_ERR_CALL_BASE - static_cast<ZenStatus>(CallRefusal::NotOffered));
    }
    std::string role;
    std::string output;
    if (!name_at(d.cx, d.b.memory, u32(args, 0), role) ||
        !name_at(d.cx, d.b.memory, u32(args, 3), output)) {
        return outside_name();
    }
    const std::uint8_t* p = nullptr;
    if (!d.bytes(u32(args, 1), u32(args, 2), &p)) {
        return outside_bytes();
    }
    Held held[2] = {Held(d.b), Held(d.b)};
    Lent lent{0, d.b.deadline};
    (void)wasmtime_context_get_fuel(d.cx, &lent.steps);
    ZenStatus st = ZEN_ERR;
    {
        const Lending lending(lent);
        st = d.b.host->call(d.b.host->ctx, role.c_str(), p, u32(args, 2), output.c_str(),
                            u32(args, 4), ZenByteSink{&held[0], &held_write},
                            ZenByteSink{&held[1], &held_write});
    }
    (void)wasmtime_context_set_fuel(d.cx, lent.steps);
    if (wasm_trap_t* t = deliver_reading(d.b, 0, ZenSenseBy{}, held)) {
        return t;
    }
    return answer(results, st);
}

BOX_CB(zh_sense_offer) {
    BOX_UNUSED;
    Door d(caller);
    if (!d.open(&ZenHostApi::sense_offer)) {
        return answer(results, ZEN_ERR_REFUSED);
    }
    const std::uint8_t* p = nullptr;
    if (!d.bytes(u32(args, 1), u32(args, 2), &p)) {
        return outside_bytes();
    }
    return answer(results, d.b.host->sense_offer(d.b.host->ctx, u64(args, 0), p, u32(args, 2)));
}

// ---- the WASI calls wasi-libc makes, answered without reaching the world ------------------------

constexpr ZenStatus kWasiBadDescriptor = 8; // EBADF
constexpr ZenStatus kWasiNoSuchCall = 52;   // ENOSYS

/// An empty environment, or an empty argument list: two counts written as zero.
BOX_CB(wasi_empty_sizes) {
    BOX_UNUSED;
    Door d(caller);
    std::uint8_t* first = nullptr;
    std::uint8_t* second = nullptr;
    if (!span(d.cx, d.b.memory, u32(args, 0), 4, &first) ||
        !span(d.cx, d.b.memory, u32(args, 1), 4, &second)) {
        return trap("a WASI size query named memory outside the module");
    }
    std::memset(first, 0, 4);
    std::memset(second, 0, 4);
    return answer(results, 0);
}

/// The entries of an empty list: nothing to write.
BOX_CB(wasi_empty_list) {
    BOX_UNUSED;
    (void)caller;
    return answer(results, 0);
}

/// No clock: a timer is a reach no grant names.
BOX_CB(wasi_no_clock) {
    BOX_UNUSED;
    (void)caller;
    return answer(results, kWasiNoSuchCall);
}

/// No descriptor exists and no directory is preopened.
BOX_CB(wasi_bad_descriptor) {
    BOX_UNUSED;
    (void)caller;
    return answer(results, kWasiBadDescriptor);
}

/// Standard output and error only, kept to `kBoxLogBytes` an entry for one diagnostic line.
BOX_CB(wasi_fd_write) {
    BOX_UNUSED;
    Door d(caller);
    const std::uint32_t fd = u32(args, 0);
    if (fd != 1 && fd != 2) {
        return answer(results, kWasiBadDescriptor);
    }
    const std::uint32_t n = u32(args, 2);
    std::uint8_t* iov = nullptr;
    if (n > 1024 || !span(d.cx, d.b.memory, u32(args, 1), n * 8u, &iov)) {
        return trap("fd_write named its buffers outside the module");
    }
    std::uint32_t total = 0;
    for (std::uint32_t i = 0; i < n; ++i) {
        std::uint32_t offset = 0;
        std::uint32_t length = 0;
        std::memcpy(&offset, iov + i * 8u, 4);
        std::memcpy(&length, iov + i * 8u + 4u, 4);
        std::uint8_t* p = nullptr;
        if (!span(d.cx, d.b.memory, offset, length, &p)) {
            return trap("fd_write named bytes outside the module");
        }
        const std::size_t room = kBoxLogBytes > d.b.log.size() ? kBoxLogBytes - d.b.log.size() : 0;
        const std::size_t keep = std::min<std::size_t>(length, room);
        d.b.log.append(reinterpret_cast<const char*>(p), keep);
        d.b.log_dropped += length - keep;
        total += length;
    }
    std::uint8_t* written = nullptr;
    if (!span(d.cx, d.b.memory, u32(args, 3), 4, &written)) {
        return trap("fd_write named its count outside the module");
    }
    std::memcpy(written, &total, 4);
    return answer(results, 0);
}

/// The module ending itself is a trap, supervised as any other.
BOX_CB(wasi_proc_exit) {
    BOX_UNUSED;
    (void)caller;
    return trap("the module called proc_exit(" + std::to_string(args[0].of.i32) + ")");
}

#undef BOX_CB
#undef BOX_UNUSED

/// One import the box defines. `params` and `returns` spell the types, `i` for i32 and `I` for
/// i64.
struct Import {
    const char* module;
    const char* name;
    const char* params;
    const char* returns;
    wasmtime_func_callback_t callback;
};

constexpr const char* kHost = "zen_host";
constexpr const char* kWasi = "wasi_snapshot_preview1";

/// The whole import set: one door per `ZenHostApi` slot and the host sink, and the WASI calls
/// wasi-libc makes, each answered without reaching the world. A module importing anything else is
/// refused when it is opened, by name.
constexpr Import kImports[] = {
    {kHost, "sink_write", "iii", "", zh_sink_write},
    {kHost, "send", "IIIiii", "i", zh_send},
    {kHost, "publish", "IIii", "i", zh_publish},
    {kHost, "send_to_role", "iIIiii", "i", zh_send_to_role},
    {kHost, "defer_answer", "", "I", zh_defer_answer},
    {kHost, "answer_deferred", "Iii", "i", zh_answer_deferred},
    {kHost, "release_deferred", "I", "", zh_release_deferred},
    {kHost, "answer", "ii", "i", zh_answer},
    {kHost, "role_send", "iIIIiii", "i", zh_role_send},
    {kHost, "role_send_to_role", "iiIIiii", "i", zh_role_send_to_role},
    {kHost, "role_publish", "iIIiii", "i", zh_role_publish},
    {kHost, "sense_claim", "iii", "i", zh_sense_claim},
    {kHost, "sense_role_claim", "iiii", "i", zh_sense_role_claim},
    {kHost, "sense_observe", "Iiii", "i", zh_sense_observe},
    {kHost, "sense_observe_role", "iiii", "i", zh_sense_observe_role},
    {kHost, "sense_offer", "Iii", "i", zh_sense_offer},
    {kHost, "ask", "iIiIIiii", "i", zh_ask},
    {kHost, "call", "iiiii", "i", zh_call},
    {kWasi, "environ_sizes_get", "ii", "i", wasi_empty_sizes},
    {kWasi, "environ_get", "ii", "i", wasi_empty_list},
    {kWasi, "args_sizes_get", "ii", "i", wasi_empty_sizes},
    {kWasi, "args_get", "ii", "i", wasi_empty_list},
    {kWasi, "clock_time_get", "iIi", "i", wasi_no_clock},
    {kWasi, "fd_close", "i", "i", wasi_bad_descriptor},
    {kWasi, "fd_fdstat_get", "ii", "i", wasi_bad_descriptor},
    {kWasi, "fd_prestat_get", "ii", "i", wasi_bad_descriptor},
    {kWasi, "fd_prestat_dir_name", "iii", "i", wasi_bad_descriptor},
    {kWasi, "fd_seek", "iIii", "i", wasi_bad_descriptor},
    {kWasi, "fd_write", "iiii", "i", wasi_fd_write},
    {kWasi, "proc_exit", "i", "", wasi_proc_exit},
};

wasm_valtype_vec_t types(const char* spelled) {
    std::vector<wasm_valtype_t*> v;
    for (const char* c = spelled; *c != '\0'; ++c) {
        v.push_back(wasm_valtype_new(static_cast<wasm_valkind_t>(*c == 'I' ? WASM_I64 : WASM_I32)));
    }
    wasm_valtype_vec_t out;
    wasm_valtype_vec_new(&out, v.size(), v.data());
    return out;
}

/// Every import is called through here, with its `Import` as `env`. An import is the host's
/// work, which no step counts, so this is where an entry's time is read: past its deadline the
/// instance traps before the door does anything. And no C++ exception leaves a door, since
/// the frames under it are the runtime's, which none may cross.
wasm_trap_t* at_door(void* env, wasmtime_caller_t* caller, const wasmtime_val_t* args,
                     std::size_t nargs, wasmtime_val_t* results, std::size_t nresults) {
    if (Clock::now() > box_of(caller)->deadline) {
        return trap("the module ran past one entry's time (" +
                    std::to_string(kBoxEntryMilliseconds) + " ms)");
    }
    try {
        return static_cast<const Import*>(env)->callback(nullptr, caller, args, nargs, results,
                                                         nresults);
    } catch (const std::exception& e) {
        return trap("a door failed in the host: " + plain(e.what()));
    } catch (...) {
        return trap("a door failed in the host");
    }
}

void define_imports(wasmtime_linker_t* linker, std::string& error) {
    for (const Import& im : kImports) {
        wasm_valtype_vec_t params = types(im.params);
        wasm_valtype_vec_t returns = types(im.returns);
        wasm_functype_t* ft = wasm_functype_new(&params, &returns);
        if (wasmtime_error_t* e = wasmtime_linker_define_func(
                linker, im.module, std::strlen(im.module), im.name, std::strlen(im.name), ft,
                at_door, const_cast<Import*>(&im), nullptr)) {
            error = "the box could not define " + std::string(im.module) + "." + im.name + ": " +
                    error_text(e);
        }
        wasm_functype_delete(ft);
    }
}

bool defined(std::string_view module, std::string_view name) {
    for (const Import& im : kImports) {
        if (module == im.module && name == im.name) {
            return true;
        }
    }
    return false;
}

/// The imports of one module that a box never grants: the first `kBoxImportsNamed` by
/// `module.name`, each name the module's own bytes and so said through `plain`, and all counted.
struct Refused {
    std::string named;
    std::size_t count = 0;

    void add(std::string_view module, std::string_view name, const char* note = "") {
        if (count < kBoxImportsNamed) {
            named += (count == 0 ? "" : ", ") + plain(module) + "." + plain(name) + note;
        }
        ++count;
    }
    /// The refusal, or nothing when every import is the box's.
    std::string words() const {
        if (count == 0) {
            return {};
        }
        return "the module imports what a box never grants: " + named +
               (count > kBoxImportsNamed
                    ? " and " + std::to_string(count - kBoxImportsNamed) + " more"
                    : "");
    }
};

/// A module's bytes, read forward; reading past their end clears `ok` and reads zero.
struct WasmBytes {
    const std::uint8_t* at;
    const std::uint8_t* end;
    bool ok = true;

    std::size_t left() const { return static_cast<std::size_t>(end - at); }
    std::uint8_t byte() {
        if (at == end) {
            ok = false;
            return 0;
        }
        return *at++;
    }
    /// An unsigned 32-bit number as WebAssembly writes it (LEB128), five bytes at most.
    std::uint32_t number() {
        std::uint32_t v = 0;
        for (unsigned shift = 0; shift < 35; shift += 7) {
            const std::uint8_t c = byte();
            v |= static_cast<std::uint32_t>(c & 0x7f) << shift;
            if (!ok || (c & 0x80) == 0) {
                return v;
            }
        }
        ok = false;
        return 0;
    }
    std::string_view name() {
        const std::uint32_t length = number();
        if (!ok || length > left()) {
            ok = false;
            return {};
        }
        const std::string_view out(reinterpret_cast<const char*>(at), length);
        at += length;
        return out;
    }
};

/// The imports `wasm` names that a box never grants, read from its import section before
/// anything is compiled: a module importing one is refused at the cost of reading its bytes. A
/// box's imports are all functions, so an import of any other kind is refused too, whatever its
/// name. Bytes this cannot follow refuse nothing here; the compiler judges them, and
/// `undefined_imports` judges what it compiled.
Refused imports_refused_in(std::string_view wasm) {
    static constexpr std::uint8_t kCoreModule[8] = {0x00, 'a', 's', 'm', 0x01, 0x00, 0x00, 0x00};
    constexpr std::uint8_t kImportSection = 2;
    constexpr std::uint8_t kFunction = 0;
    Refused refused;
    if (wasm.size() < sizeof(kCoreModule) ||
        std::memcmp(wasm.data(), kCoreModule, sizeof(kCoreModule)) != 0) {
        return refused;
    }
    const auto* const first = reinterpret_cast<const std::uint8_t*>(wasm.data());
    WasmBytes in{first + sizeof(kCoreModule), first + wasm.size()};
    while (in.left() > 0) {
        const std::uint8_t id = in.byte();
        const std::uint32_t size = in.number();
        if (!in.ok || size > in.left()) {
            return refused;
        }
        if (id != kImportSection) {
            in.at += size;
            continue;
        }
        WasmBytes section{in.at, in.at + size};
        const std::uint32_t imports = section.number();
        for (std::uint32_t i = 0; i < imports; ++i) {
            const std::string_view module = section.name();
            const std::string_view name = section.name();
            const std::uint8_t kind = section.byte();
            if (!section.ok) {
                break;
            }
            if (kind != kFunction) {
                // The other kinds are spelled in ways this does not read, so it stops at the
                // first: one is enough to refuse the module.
                refused.add(module, name, " (not a function)");
                break;
            }
            (void)section.number(); // the index of its type
            if (!defined(module, name)) {
                refused.add(module, name);
            }
        }
        return refused; // a module has one import section
    }
    return refused;
}

/// What `wasm` keeps between two entries beside its memory, read from its own global section, in
/// words; empty when that is nothing. Every wasm32 toolchain keeps one global its code changes,
/// the stack pointer, which is where it began whenever no entry runs: a second is state. A global
/// whose first value is spelled in a way this does not read is taken for state.
std::string beside_memory_in(std::string_view wasm) {
    constexpr std::size_t kHeader = 8;
    constexpr std::uint8_t kGlobalSection = 6;
    constexpr std::uint8_t kI32 = 0x7f, kI64 = 0x7e, kI32Const = 0x41, kI64Const = 0x42, kEnd = 0x0b;
    static constexpr const char* kUnread = "globals the box cannot read";
    if (wasm.size() < kHeader) {
        return "";
    }
    const auto* const first = reinterpret_cast<const std::uint8_t*>(wasm.data());
    WasmBytes in{first + kHeader, first + wasm.size()};
    while (in.left() > 0) {
        const std::uint8_t id = in.byte();
        const std::uint32_t size = in.number();
        if (!in.ok || size > in.left()) {
            return kUnread;
        }
        WasmBytes section{in.at, in.at + size};
        in.at += size;
        if (id != kGlobalSection) {
            continue;
        }
        std::uint32_t changing = 0;
        const std::uint32_t globals = section.number();
        for (std::uint32_t i = 0; i < globals; ++i) {
            const std::uint8_t type = section.byte();
            changing += section.byte() != 0 ? 1u : 0u;
            const std::uint8_t with = section.byte();
            const bool plain_value = (type == kI32 && with == kI32Const) ||
                                     (type == kI64 && with == kI64Const);
            while (plain_value && section.ok && (section.byte() & 0x80) != 0) {
            }
            if (!plain_value || section.byte() != kEnd || !section.ok) {
                return kUnread;
            }
        }
        if (changing > 1) {
            return std::to_string(changing) + " globals its code changes";
        }
    }
    return "";
}

/// Every import of the compiled `module` the box does not define.
Refused undefined_imports(const wasmtime_module_t* module) {
    Refused refused;
    wasm_importtype_vec_t imports;
    wasmtime_module_imports(module, &imports);
    for (std::size_t i = 0; i < imports.size; ++i) {
        const wasm_name_t* m = wasm_importtype_module(imports.data[i]);
        const wasm_name_t* n = wasm_importtype_name(imports.data[i]);
        const std::string_view mv(m->data, m->size);
        const std::string_view nv(n->data, n->size);
        if (!defined(mv, nv)) {
            refused.add(mv, nv);
        }
    }
    wasm_importtype_vec_delete(&imports);
    return refused;
}

// ---- stores and instances -----------------------------------------------------------------------

void drop_store(Box& b) {
    if (b.store != nullptr) {
        wasmtime_store_delete(b.store);
        count(&BoxCounts::stores_closed);
    }
    b.store = nullptr;
    b.cx = nullptr;
    b.weave = 0;
}

void apply_limits(Box& b) {
    // One instance, one memory and one table a store; the memory as the grant gave it.
    wasmtime_store_limiter(b.store, b.memory_limit, 100'000, 1, 1, 1);
}

bool export_func(Box& b, const char* name, wasmtime_func_t& out) {
    wasmtime_extern_t ex;
    if (!wasmtime_instance_export_get(b.cx, &b.instance, name, std::strlen(name), &ex)) {
        return false;
    }
    if (ex.kind != WASMTIME_EXTERN_FUNC) {
        wasmtime_extern_delete(&ex);
        return false;
    }
    out = ex.of.func;
    return true;
}

/// A fresh store and instance of the box's module, its static initialisation run; nothing of the
/// weave is made yet. False with `why` when the module cannot be run as a weave; while `judging`,
/// a module that says its version runs lacking other exports, and they are kept in `missing`.
/// The module's start is an entry of its own, or runs on what `lent` holds.
bool instantiate(Box& b, std::string& why, bool judging = false, const Lent* lent = nullptr) {
    const EngineHeld& runtime = b.module->runtime();
    b.store = wasmtime_store_new(runtime->engine, &b, nullptr);
    b.cx = wasmtime_store_context(b.store);
    count(&BoxCounts::stores_opened);
    apply_limits(b);
    begin_entry(b);
    if (lent != nullptr) {
        (void)wasmtime_context_set_fuel(b.cx, lent->steps);
        b.deadline = lent->deadline;
    }
    wasm_trap_t* t = nullptr;
    if (wasmtime_error_t* err =
            wasmtime_linker_instantiate(runtime->linker, b.cx, b.module->get(), &b.instance, &t)) {
        why = "the module did not instantiate: " + error_text(err);
        return false;
    }
    if (t != nullptr) {
        why = "the module trapped while instantiating: " + trap_text(t);
        return false;
    }
    wasmtime_extern_t ex;
    if (!wasmtime_instance_export_get(b.cx, &b.instance, "memory", 6, &ex) ||
        ex.kind != WASMTIME_EXTERN_MEMORY) {
        why = "the module exports no memory";
        return false;
    }
    b.memory = ex.of.memory;
    struct Named {
        const char* name;
        wasmtime_func_t Exports::*slot;
    };
    static constexpr Named kTable[] = {
        {"_initialize", &Exports::initialize}, {"zw_abi_version", &Exports::abi_version},
        {"zw_alloc", &Exports::alloc},         {"zw_free", &Exports::free},
        {"zw_create", &Exports::create},       {"zw_destroy", &Exports::destroy},
        {"zw_describe", &Exports::describe},   {"zw_snapshot", &Exports::snapshot},
        {"zw_policy", &Exports::policy},       {"zw_revive", &Exports::revive},
        {"zw_handle", &Exports::handle},       {"zw_claim_published", &Exports::claim_published},
        {"zw_sink_deliver", &Exports::sink_deliver},
        {"zw_abi_manifest_version", &Exports::manifest_version}};
    std::string missing;
    bool versioned = true;
    for (const Named& n : kTable) {
        if (!export_func(b, n.name, b.fn.*n.slot)) {
            missing += (missing.empty() ? "" : ", ") + std::string(n.name);
            versioned = versioned && n.slot != &Exports::initialize &&
                        n.slot != &Exports::abi_version;
        }
    }
    // A module that says its version is judged by it first, so one built against another
    // table is refused by its version, not by the exports that table did not have.
    if (!missing.empty() && !(judging && versioned)) {
        why = "the module does not export the weave table a box drives: " + missing;
        return false;
    }
    b.missing = missing;
    // The doors appended at 14: an older module lacks them, and is made with no value.
    std::string missing_creation;
    for (const auto& [name, slot] : {std::pair{"zw_describe_creation", &Exports::describe_creation},
                                     std::pair{"zw_create_with", &Exports::create_with}}) {
        if (!export_func(b, name, b.fn.*slot)) {
            missing_creation += (missing_creation.empty() ? "" : ", ") + std::string(name);
        }
    }
    b.fn.creation = missing_creation.empty();
    b.missing_creation = missing_creation;
    // The door appended at 17: an older module provides nothing.
    b.fn.provides = export_func(b, "zw_provide", b.fn.provide);
    if (!call(b.cx, b.fn.initialize, nullptr, 0, nullptr, 0, why)) {
        why = "the module trapped in its static initialisation: " + why;
        return false;
    }
    return true;
}

/// The ABI version the module's weave was built against, read through its own export.
bool abi_version_of(Box& b, std::uint32_t& version, std::string& why) {
    begin_entry(b);
    wasmtime_val_t r;
    if (!call(b.cx, b.fn.abi_version, nullptr, 0, &r, 1, why)) {
        why = "the module trapped reporting its ABI version: " + why;
        return false;
    }
    version = static_cast<std::uint32_t>(r.of.i32);
    return true;
}

/// The manifest version the module's weave writes, read through its own export.
bool manifest_version_of(Box& b, std::uint32_t& version, std::string& why) {
    begin_entry(b);
    wasmtime_val_t r;
    if (!call(b.cx, b.fn.manifest_version, nullptr, 0, &r, 1, why)) {
        why = "the module trapped reporting its manifest version: " + why;
        return false;
    }
    version = static_cast<std::uint32_t>(r.of.i32);
    return true;
}

void str_write(void* ctx, const std::uint8_t* data, std::size_t len) {
    static_cast<std::string*>(ctx)->append(reinterpret_cast<const char*>(data), len);
}

/// Run one of the slots that write bytes (describe, snapshot, policy) into `out`. False with
/// `why` empty when the weave answered a failing status, non-empty when the module trapped.
bool emit(Box& b, const wasmtime_func_t& f, std::string& out, std::string& why) {
    begin_entry(b);
    b.sink = ZenByteSink{&out, &str_write};
    wasmtime_val_t a[2] = {i32v(b.weave), i32v(0)};
    wasmtime_val_t r;
    const bool ok = call(b.cx, f, a, 2, &r, 1, why);
    b.sink = ZenByteSink{};
    return ok && r.of.i32 == ZEN_OK;
}

/// Make the weave in the box's instance; its refusal's words go to `refusal`.
bool make_weave(Box& b, ZenByteSink refusal, std::string& why) {
    begin_entry(b);
    wasmtime_val_t r;
    bool ok = false;
    if (!b.made) {
        b.sink = refusal;
        wasmtime_val_t a = i32v(0);
        ok = call(b.cx, b.fn.create, &a, 1, &r, 1, why);
    } else {
        const std::int32_t p = copy_in(b, reinterpret_cast<const std::uint8_t*>(b.made_with.data()),
                                       b.made_with.size(), why);
        if (p == 0) {
            why = "the value it is made with could not be handed to the module: " + why;
            return false;
        }
        b.sink = refusal;
        wasmtime_val_t a[3] = {i32v(0), i32v(p),
                               i32v(static_cast<std::int32_t>(b.made_with.size()))};
        ok = call(b.cx, b.fn.create_with, a, 3, &r, 1, why);
        if (ok) {
            free_in(b, p);
        }
    }
    b.sink = ZenByteSink{};
    if (!ok) {
        why = "the module trapped while making its weave: " + why;
        return false;
    }
    b.weave = r.of.i32;
    return b.weave != 0; // zero: the weave refused its making, in its own words
}

/// The reload budget the weave's own lifecycle policy names, read through the gate; the box gives
/// no more of it than `kBoxMaxReloads`. A policy the gate refuses leaves no budget: the first
/// trap quarantines. A trap reading it sets `why`.
std::int64_t max_reloads_of(Box& b, std::string& why) {
    std::string bytes;
    if (!emit(b, b.fn.policy, bytes, why)) {
        return 0;
    }
    Admission a = admit(parse(bytes), lifecycle_policy_schema());
    if (!a.ok()) {
        return 0;
    }
    return std::max<std::int64_t>(0, a.value().get("max_reloads")->as_int());
}

/// One line on the host's standard error, the box's only voice of its own. Whatever in it a
/// module or the runtime chose went through `plain`, so the line is one line.
void say(const std::string& line) { std::fputs(("[loom box] " + line + "\n").c_str(), stderr); }

void flush_log(Box& b) {
    if (b.log.empty() && b.log_dropped == 0) {
        return;
    }
    std::string line = "the module wrote: " + plain(b.log);
    if (b.log_dropped != 0) {
        line += " [" + std::to_string(b.log_dropped) + " bytes dropped]";
    }
    say(line);
    b.log.clear();
    b.log_dropped = 0;
}

/// After a trap: a fresh instance revived from the host-held state, while the weave's budget
/// lasts; then quarantine, where every slot fails and the last good state is still said. A
/// trapped instance's memory is never read again.
void recover(Box& b) {
    drop_store(b);
    if (b.reloads >= b.max_reloads) {
        b.quarantined = true;
        say("quarantined after " + std::to_string(b.reloads) + " reload(s); the last trap: " +
            b.last_trap);
        return;
    }
    ++b.reloads;
    std::string why;
    std::string words;
    if (!instantiate(b, why) || !make_weave(b, ZenByteSink{&words, &str_write}, why)) {
        b.quarantined = true;
        drop_store(b);
        say("a reload failed, quarantined: " + why + plain(words));
        return;
    }
    if (b.have_good) {
        begin_entry(b);
        const std::int32_t p = copy_in(
            b, reinterpret_cast<const std::uint8_t*>(b.last_good.data()), b.last_good.size(), why);
        wasmtime_val_t a[3] = {i32v(b.weave), i32v(p),
                               i32v(static_cast<std::int32_t>(b.last_good.size()))};
        wasmtime_val_t r;
        if (p == 0 || !call(b.cx, b.fn.revive, a, 3, &r, 1, why) || r.of.i32 != ZEN_OK) {
            b.quarantined = true;
            drop_store(b);
            say("a revival failed, quarantined: " + why);
            return;
        }
        free_in(b, p);
    }
    say("reload " + std::to_string(b.reloads) + " of " + std::to_string(b.max_reloads) +
        " after a trap: " + b.last_trap);
}

/// Take the weave's state after an entry that completed, for a revival after a later trap.
void hold_state(Box& b) {
    std::string snap;
    std::string why;
    if (emit(b, b.fn.snapshot, snap, why)) {
        b.last_good = std::move(snap);
        b.have_good = true;
    } else if (!why.empty()) {
        b.last_trap = why;
        recover(b);
    }
}

bool live(const Box& b) { return !b.quarantined && b.store != nullptr; }

// ---- the descriptor -----------------------------------------------------------------------------

void* box_slot_create(ZenByteSink refusal) {
    static constexpr std::string_view kWords =
        "a boxed weave is made through its module, not through the descriptor";
    if (refusal.write != nullptr) {
        refusal.write(refusal.ctx, reinterpret_cast<const std::uint8_t*>(kWords.data()),
                      kWords.size());
    }
    return nullptr;
}

void box_slot_destroy(void* instance) {
    auto* b = static_cast<Box*>(instance);
    if (b == nullptr) {
        return;
    }
    if (live(*b)) {
        std::string why;
        begin_entry(*b);
        wasmtime_val_t a = i32v(b->weave);
        (void)call(b->cx, b->fn.destroy, &a, 1, nullptr, 0, why);
    }
    drop_store(*b);
    delete b;
}

ZenStatus emit_slot(void* instance, ZenByteSink sink, wasmtime_func_t Exports::*slot) {
    auto* b = static_cast<Box*>(instance);
    if (!live(*b)) {
        // A quarantined box still says its last good state, so a reload can carry it away.
        if (slot == &Exports::snapshot && b->have_good) {
            sink.write(sink.ctx, reinterpret_cast<const std::uint8_t*>(b->last_good.data()),
                       b->last_good.size());
            return ZEN_OK;
        }
        return ZEN_ERR;
    }
    std::string out;
    std::string why;
    if (!emit(*b, b->fn.*slot, out, why)) {
        if (!why.empty()) {
            b->last_trap = why;
            recover(*b);
        }
        return ZEN_ERR;
    }
    sink.write(sink.ctx, reinterpret_cast<const std::uint8_t*>(out.data()), out.size());
    return ZEN_OK;
}

ZenStatus box_slot_describe(void* i, ZenByteSink s) { return emit_slot(i, s, &Exports::describe); }
ZenStatus box_slot_snapshot(void* i, ZenByteSink s) { return emit_slot(i, s, &Exports::snapshot); }
ZenStatus box_slot_policy(void* i, ZenByteSink s) { return emit_slot(i, s, &Exports::policy); }

/// Bytes in, one status out; a trap is a failed call and a recovery.
ZenStatus bytes_slot(Box& b, const wasmtime_func_t& f, const std::uint8_t* data, std::size_t len) {
    if (!live(b)) {
        return ZEN_ERR;
    }
    begin_entry(b);
    std::string why;
    const std::int32_t p = copy_in(b, data, len, why);
    if (p != 0) {
        wasmtime_val_t a[3] = {i32v(b.weave), i32v(p), i32v(static_cast<std::int32_t>(len))};
        wasmtime_val_t r;
        if (call(b.cx, f, a, 3, &r, 1, why)) {
            free_in(b, p);
            return r.of.i32;
        }
    }
    b.last_trap = why;
    recover(b);
    return ZEN_ERR;
}

ZenStatus box_slot_revive(void* instance, const uint8_t* state, size_t len) {
    auto* b = static_cast<Box*>(instance);
    const ZenStatus st = bytes_slot(*b, b->fn.revive, state, len);
    if (st == ZEN_OK) {
        hold_state(*b);
    }
    return st;
}

ZenStatus box_slot_claim_published(void* instance, const uint8_t* value, size_t len) {
    auto* b = static_cast<Box*>(instance);
    const ZenStatus st = bytes_slot(*b, b->fn.claim_published, value, len);
    if (live(*b)) {
        hold_state(*b);
    }
    return st;
}

/// A delivery's facts as a module reads them: `ZenDelivery` in wasm32's layout, its two role
/// pointers four bytes each. The glue holds the module's side of it to the same offsets
/// (cmake/loom-wasm-glue.cpp).
namespace wasm32_delivery {
constexpr std::uint32_t kSize = 0, kProvenance = 4, kSender = 8, kReplyTo = 16, kCorrelation = 24,
                        kAttestedSequence = 32, kAuthoredRole = 40, kAddressedRole = 44,
                        kTurn = 48, kTurnMs = 56, kTurnDateMs = 64, kBytes = 72;
} // namespace wasm32_delivery

/// A host string copied into fresh module memory, NUL-terminated; 0 for NULL. False on failure.
bool copy_name_in(Box& b, const char* name, std::int32_t& at, std::string& why) {
    at = 0;
    if (name == nullptr) {
        return true;
    }
    at = copy_in(b, reinterpret_cast<const std::uint8_t*>(name), std::strlen(name) + 1, why);
    return at != 0;
}

ZenStatus box_slot_handle(void* instance, const ZenDelivery* d, const uint8_t* payload,
                          size_t len, const ZenHostApi* host) {
    auto* b = static_cast<Box*>(instance);
    if (!live(*b)) {
        return ZEN_ERR;
    }
    begin_entry(*b);
    std::string why;
    // The host's own delivery is this build's, so every field it names is there.
    const std::int32_t p = copy_in(*b, payload, len, why);
    std::int32_t authored = 0;
    std::int32_t addressed = 0;
    std::int32_t facts = 0;
    bool trapped = p == 0 || !copy_name_in(*b, d->authored_role, authored, why) ||
                   !copy_name_in(*b, d->addressed_role, addressed, why);
    if (!trapped) {
        namespace w = wasm32_delivery;
        std::uint8_t image[w::kBytes] = {};
        const auto put = [&](std::uint32_t at, const void* v, std::size_t n) {
            std::memcpy(image + at, v, n);
        };
        const std::uint32_t size = w::kBytes;
        put(w::kSize, &size, 4);
        put(w::kProvenance, &d->provenance, 4);
        put(w::kSender, &d->sender, 8);
        put(w::kReplyTo, &d->reply_to, 8);
        put(w::kCorrelation, &d->correlation, 8);
        put(w::kAttestedSequence, &d->attested_sequence, 8);
        put(w::kAuthoredRole, &authored, 4);
        put(w::kAddressedRole, &addressed, 4);
        // The turn's time only where the grant gives it: the box withholds the clock.
        if (b->knows_time && d->turn == ZEN_TURN_KNOWN) {
            put(w::kTurn, &d->turn, 4);
            put(w::kTurnMs, &d->turn_ms, 8);
            put(w::kTurnDateMs, &d->turn_date_ms, 8);
        }
        facts = copy_in(*b, image, sizeof(image), why);
        trapped = facts == 0;
    }
    ZenStatus st = ZEN_ERR;
    if (!trapped) {
        wasmtime_val_t a[4] = {i32v(b->weave), i32v(facts), i32v(p),
                               i32v(static_cast<std::int32_t>(len))};
        wasmtime_val_t r;
        b->host = host; // the doors exist for exactly this call
        trapped = !call(b->cx, b->fn.handle, a, 4, &r, 1, why);
        b->host = nullptr;
        if (!trapped) {
            st = r.of.i32;
            for (const std::int32_t held : {p, authored, addressed, facts}) {
                if (held != 0) {
                    free_in(*b, held);
                }
            }
        }
    }
    flush_log(*b);
    if (trapped) {
        b->last_trap = why;
        recover(*b);
        return ZEN_ERR; // the delivery did not complete: the bus records HandlerFailed
    }
    hold_state(*b);
    return st;
}

ZenStatus box_slot_provide(const std::uint8_t*, std::size_t, ZenByteSink, ZenByteSink) {
    return ZEN_ERR;
}

const ZenWeaveAbi kBoxAbi = {.abi_version     = ZEN_ABI_VERSION,
                             .size            = sizeof(ZenWeaveAbi),
                             .host_size       = sizeof(ZenHostApi),
                             .manifest_version = kManifestVersion,
                             .create          = box_slot_create,
                             .destroy         = box_slot_destroy,
                             .describe        = box_slot_describe,
                             .snapshot        = box_slot_snapshot,
                             .policy          = box_slot_policy,
                             .revive          = box_slot_revive,
                             .handle          = box_slot_handle,
                             .claim_published = box_slot_claim_published,
        .describe_creation = nullptr,
        .create_with = nullptr,
        // A boxed function runs through `box_provide`, which knows its module; this slot only
        // says the box can run one, and refuses if called.
        .provide = box_slot_provide};

/// The module file's bytes. A file past `kBoxMaxModuleBytes` is refused as soon as that much of
/// it is read, so the host never holds more of a file than a box opens.
bool read_file(const std::string& path, std::string& bytes, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "cannot read " + path;
        return false;
    }
    char piece[std::size_t{64} << 10];
    while (in.read(piece, sizeof(piece)) || in.gcount() > 0) {
        bytes.append(piece, static_cast<std::size_t>(in.gcount()));
        if (bytes.size() > kBoxMaxModuleBytes) {
            error = "the module is larger than a box opens (" +
                    std::to_string(kBoxMaxModuleBytes) + " bytes): " + path;
            return false;
        }
    }
    if (in.bad()) {
        error = "cannot read " + path;
        return false;
    }
    return true;
}

} // namespace

// ---- the backend's entry points -----------------------------------------------------------------

std::shared_ptr<BoxModule> box_open(const std::string& path, std::string& error) {
    const EngineHeld runtime;
    if (!runtime->error.empty()) {
        error = runtime->error;
        return nullptr;
    }
    std::string bytes;
    if (!read_file(path, bytes, error)) {
        return nullptr;
    }
    const std::string digest = sha256_hex_prefix(bytes, 32);
    if (std::shared_ptr<BoxModule> found = find_kept(runtime, digest)) {
        return found; // judged whole when it was first opened, and unchanged since
    }
    // Refused by name before anything is compiled: the compiler has not read the module.
    error = imports_refused_in(bytes).words();
    if (!error.empty()) {
        return nullptr;
    }
    wasmtime_module_t* compiled = nullptr;
    if (wasmtime_error_t* err =
            wasmtime_module_new(runtime->engine, reinterpret_cast<const std::uint8_t*>(bytes.data()),
                                bytes.size(), &compiled)) {
        error = "the module did not compile: " + error_text(err);
        return nullptr;
    }
    count(&BoxCounts::modules_compiled);
    auto module = std::make_shared<BoxModule>(compiled);
    // Judged again on what the compiler read, which is what would run: refused before anything
    // is instantiated, so no code of the module has run.
    error = undefined_imports(compiled).words();
    if (!error.empty()) {
        return nullptr;
    }
    // One throwaway instance, for the versions its weave was built against: refused before any
    // slot of the weave runs, by what it needs, as a native image's is. The module's host table
    // is its imports, judged by name above; its descriptor is its glue's, built with it.
    Box probe;
    probe.module = module;
    std::string why;
    // Its version judged first, alone, then its manifest's.
    ZenWeaveAbi said{};
    said.size = sizeof(ZenWeaveAbi);
    said.manifest_version = kManifestVersion;
    bool read = instantiate(probe, why, /*judging=*/true) &&
                abi_version_of(probe, said.abi_version, why);
    ZenWeaveAbi judged{};
    if (read && !detail::read_descriptor(&said, judged, why)) {
        read = false; // a version this host does not load, whatever else it lacks
    } else if (read && !probe.missing.empty()) {
        why = "the module does not export the weave table a box drives: " + probe.missing;
        read = false;
    } else if (read) {
        read = manifest_version_of(probe, said.manifest_version, why) &&
               detail::read_descriptor(&said, judged, why);
    }
    if (read && said.abi_version >= 14u && !probe.missing_creation.empty()) {
        why = "the module does not export the weave table a box drives: " + probe.missing_creation;
        read = false;
    }
    drop_store(probe);
    if (!read) {
        error = why;
        return nullptr;
    }
    module->version = said.abi_version;
    module->digest = digest;
    module->beside_memory = beside_memory_in(bytes);
    keep(runtime, digest, module);
    return module;
}

const ZenWeaveAbi* box_abi() noexcept { return &kBoxAbi; }

void* box_make(const std::shared_ptr<BoxModule>& module, ZenByteSink refusal,
               const std::uint8_t* value, std::size_t len, bool with);

void* box_create_with(const std::shared_ptr<BoxModule>& module, ZenByteSink refusal,
                      const std::uint8_t* value, std::size_t len) {
    return box_make(module, refusal, value, len, /*with=*/true);
}

void* box_create(const std::shared_ptr<BoxModule>& module, ZenByteSink refusal) {
    return box_make(module, refusal, nullptr, 0, /*with=*/false);
}

ZenStatus box_describe_creation(const std::shared_ptr<BoxModule>& module, ZenByteSink sink) {
    Box probe;
    probe.module = module;
    std::string why;
    ZenStatus st = ZEN_ERR;
    if (instantiate(probe, why)) {
        if (!probe.fn.creation) {
            st = ZEN_OK; // a module built before the creation value is made with none
        } else {
            begin_entry(probe);
            probe.sink = sink;
            wasmtime_val_t a = i32v(0);
            wasmtime_val_t r;
            if (call(probe.cx, probe.fn.describe_creation, &a, 1, &r, 1, why)) {
                st = r.of.i32;
            }
            probe.sink = ZenByteSink{};
        }
    }
    drop_store(probe);
    return st;
}

ZenStatus box_provide(const std::shared_ptr<BoxModule>& module, const std::uint8_t* argument,
                      std::size_t len, ZenByteSink answer, ZenByteSink words) {
    // A store of its own, with no delivery's doors (`host` stays null) and no weave made in it.
    // Its whole life is one entry: the module's start, the argument's copy and the function run
    // on one allowance, which is the calling entry's own when a boxed weave's entry calls.
    Lent* const lent = lent_now;
    Box fn;
    fn.module = module;
    std::string why;
    ZenStatus st = ZEN_ERR;
    if (!instantiate(fn, why, /*judging=*/false, lent)) {
        why = "the function's store could not be made: " + why;
    } else if (!fn.fn.provides) {
        why = "the module exports no provide door";
    } else {
        const std::int32_t p = copy_in(fn, argument, len, why);
        if (p != 0) {
            fn.sink = answer;
            fn.words = words;
            wasmtime_val_t a[4] = {i32v(p), i32v(static_cast<std::int32_t>(len)), i32v(0),
                                   i32v(1)};
            wasmtime_val_t r;
            if (call(fn.cx, fn.fn.provide, a, 4, &r, 1, why)) {
                st = r.of.i32;
                why.clear();
            } else {
                why = "the function trapped: " + why;
            }
            fn.sink = ZenByteSink{};
            fn.words = ZenByteSink{};
        }
    }
    if (lent != nullptr) {
        lent->steps = 0; // what the function left, and nothing if the store cannot say
        (void)wasmtime_context_get_fuel(fn.cx, &lent->steps);
    }
    drop_store(fn);
    if (!why.empty() && words.write != nullptr) {
        words.write(words.ctx, reinterpret_cast<const std::uint8_t*>(why.data()), why.size());
    }
    return st;
}

void* box_make(const std::shared_ptr<BoxModule>& module, ZenByteSink refusal,
               const std::uint8_t* value, std::size_t len, bool with) {
    auto b = std::make_unique<Box>();
    b->module = module;
    if (with) {
        b->made = true;
        b->made_with.assign(reinterpret_cast<const char*>(value), len);
    }
    std::string why;
    std::string words;
    bool made = instantiate(*b, why);
    if (made && with && !b->fn.creation) {
        why = "the module was built before a weave could be made with a value";
        made = false;
    }
    made = made && make_weave(*b, ZenByteSink{&words, &str_write}, why);
    if (made) {
        const std::int64_t named = max_reloads_of(*b, why);
        b->reloads_capped = named > kBoxMaxReloads;
        b->max_reloads = std::min(named, kBoxMaxReloads);
        if (!why.empty()) {
            why = "the module trapped saying its lifecycle policy: " + why;
            made = false;
        }
    }
    if (!made) {
        const std::string said = why.empty() ? words : "the box: " + why;
        if (refusal.write != nullptr && !said.empty()) {
            refusal.write(refusal.ctx, reinterpret_cast<const std::uint8_t*>(said.data()),
                          said.size());
        }
        drop_store(*b);
        return nullptr;
    }
    hold_state(*b);
    if (!live(*b)) {
        const std::string said = "the box: the module trapped saying its first state: " +
                                 b->last_trap;
        if (refusal.write != nullptr) {
            refusal.write(refusal.ctx, reinterpret_cast<const std::uint8_t*>(said.data()),
                          said.size());
        }
        return nullptr;
    }
    return b.release();
}

bool box_carry(const void* instance, BoxCarried& out, std::string& why) {
    const auto* b = static_cast<const Box*>(instance);
    if (!live(*b)) {
        why = "its box is quarantined after a trap";
        return false;
    }
    if (!b->module->beside_memory.empty()) {
        why = "its module keeps " + b->module->beside_memory +
              " from one entry to the next, and its memory is all that goes";
        return false;
    }
    out.digest = b->module->digest;
    out.memory.assign(reinterpret_cast<const char*>(wasmtime_memory_data(b->cx, &b->memory)),
                      wasmtime_memory_data_size(b->cx, &b->memory));
    out.weave = b->weave;
    out.reloads = b->reloads;
    out.last_good = b->last_good;
    out.have_good = b->have_good;
    out.made_with = b->made_with;
    out.made = b->made;
    return true;
}

void* box_settle(const std::shared_ptr<BoxModule>& module, const BoxCarried& from,
                 std::string& why) {
    constexpr std::size_t kPage = 65536;
    if (module->digest != from.digest) {
        why = "the module there is another than the one it runs";
        return nullptr;
    }
    if (from.memory.size() % kPage != 0 || from.reloads < 0) {
        why = "what the giver says of its box is of none";
        return nullptr;
    }
    auto b = std::make_unique<Box>();
    b->module = module;
    b->made = from.made;
    b->made_with = from.made_with;
    // Room for what it holds; the grant it gets here judges that at its mounting (`box_mount`).
    b->memory_limit = std::max(kBoxDefaultMemoryBytes,
                               static_cast<std::int64_t>(from.memory.size()));
    const auto fail = [&b] {
        drop_store(*b);
        return static_cast<void*>(nullptr);
    };
    // Its static initialisation runs, as in every instance, and all it did is written over.
    if (!instantiate(*b, why)) {
        return fail();
    }
    const std::size_t has = wasmtime_memory_data_size(b->cx, &b->memory);
    if (from.memory.size() < has) {
        why = "its memory is " + std::to_string(from.memory.size()) +
              " bytes, and a box of this module holds no less than " + std::to_string(has);
        return fail();
    }
    std::uint64_t before = 0;
    if (from.memory.size() > has) {
        if (wasmtime_error_t* err = wasmtime_memory_grow(
                b->cx, &b->memory, (from.memory.size() - has) / kPage, &before)) {
            why = "its memory could not be had: " + error_text(err);
            return fail();
        }
    }
    std::memcpy(wasmtime_memory_data(b->cx, &b->memory), from.memory.data(), from.memory.size());
    b->weave = from.weave;
    b->reloads = from.reloads;
    b->last_good = from.last_good;
    b->have_good = from.have_good;
    // Asked of the weave itself, as when it was made: the first entry it takes here.
    const std::int64_t named = max_reloads_of(*b, why);
    b->reloads_capped = named > kBoxMaxReloads;
    b->max_reloads = std::min(named, kBoxMaxReloads);
    if (!why.empty()) {
        why = "the module trapped saying its lifecycle policy: " + why;
        return fail();
    }
    return b.release();
}

bool box_rest() {
    TheEngine& the = the_engine();
    std::deque<Kept> gone; // let go outside the lock, which the end of a module takes
    {
        const std::lock_guard<std::mutex> hold(the.lock);
        if (the.made != nullptr) {
            gone.swap(the.made->kept);
        }
    }
    gone.clear();
    Engine* last = nullptr;
    {
        const std::lock_guard<std::mutex> hold(the.lock);
        if (the.held != 0) {
            return false;
        }
        last = std::exchange(the.made, nullptr);
    }
    if (last != nullptr) {
        wasmtime_linker_delete(last->linker);
        wasm_engine_delete(last->engine);
        delete last;
    }
    return true;
}

bool box_mount(void* instance, const Grant& grant, std::string& why) {
    auto* b = static_cast<Box*>(instance);
    b->knows_time = grant.knows_time();
    std::string refused;
    auto refuse = [&refused](const std::string& part) {
        refused += (refused.empty() ? "" : "; ") + part;
    };
    if (grant.os_capabilities() != os_cap::None) {
        std::string caps;
        if (grant.has_os_capability(os_cap::Network)) {
            caps = "network";
        }
        if (grant.has_os_capability(os_cap::SpawnProcess)) {
            caps += std::string(caps.empty() ? "" : " and ") + "process spawning";
        }
        refuse("it gives OS capabilities (" + (caps.empty() ? std::string("unnamed") : caps) +
               "), and a box reaches nothing but the host's doors");
    }
    if (grant.filesystem() != FsAccess::None) {
        refuse(std::string("it gives filesystem access (") + fs_access_name(grant.filesystem()) +
               "), and a box has no filesystem");
    }
    const ResourceLimits& res = grant.resources();
    if (res.cpu_weight != 0) {
        refuse("it gives a cpu weight (" + std::to_string(res.cpu_weight) +
               "), and a box runs on the host's own thread");
    }
    std::int64_t limit = kBoxDefaultMemoryBytes;
    if (res.unlimited_memory) {
        limit = -1; // wasm32's own ceiling
    } else if (res.memory_bytes > 0) {
        limit = res.memory_bytes;
    }
    if (live(*b) && limit >= 0) {
        const std::size_t held = wasmtime_memory_data_size(b->cx, &b->memory);
        if (static_cast<std::uint64_t>(held) > static_cast<std::uint64_t>(limit)) {
            refuse("its memory (" + std::to_string(limit) + " bytes) is less than the module " +
                   "already holds (" + std::to_string(held) + " bytes)");
        }
    }
    if (!refused.empty()) {
        why = "a box cannot carry this grant, and narrows none: " + refused;
        return false;
    }
    b->memory_limit = limit;
    b->memory_default = !res.unlimited_memory && res.memory_bytes <= 0;
    if (b->store != nullptr) {
        apply_limits(*b);
    }
    return true;
}

std::string box_containment(const void* instance) {
    const auto* b = static_cast<const Box*>(instance);
    // ASCII only, as `containment_note()` is: a host may print it before any console setup.
    std::string s = "boxed (WebAssembly, in-process, Wasmtime " WASMTIME_VERSION ")";
    // Quarantine follows the weave's last reload, or a reload or revival that failed earlier.
    s += b->quarantined ? "; quarantined: dead after a trap, " + std::to_string(b->reloads) +
                              " of " + std::to_string(b->max_reloads) + " reload(s) spent."
                        : ": crash-contained, reaching only its own memory and the host's doors.";
    constexpr std::int64_t kMiB = std::int64_t{1} << 20;
    if (b->memory_limit < 0) {
        s += " memory: wasm32's own 4GiB (the grant lifts the box's bound).";
    } else {
        s += " memory<=" +
             (b->memory_limit % kMiB == 0 ? std::to_string(b->memory_limit / kMiB) + "MiB"
                                          : std::to_string(b->memory_limit) + " bytes") +
             (b->memory_default ? " (the box's default: the grant names none)."
                                : " (the grant's).");
    }
    s += " steps<=" + std::to_string(kBoxStepsPerEntry) + " an entry from the host.";
    s += " time<=" + std::to_string(kBoxEntryMilliseconds) +
         "ms an entry, read at each import and not between them.";
    s += " reach: no filesystem, no network, no clock, no process; every import outside the "
         "host's doors is refused at open.";
    if (!b->quarantined) {
        s += " reloads after a trap: " + std::to_string(b->reloads) + " of " +
             std::to_string(b->max_reloads) + " spent";
        s += b->reloads_capped ? " (a box's most: its weave's policy names more)." : ".";
    }
    s += " honest scope: escape-tier for memory and reach, bounded by the runtime's correctness; "
         "abuse-tier for time; nothing for side channels.";
    return s;
}

BoxCounts box_counts() noexcept {
    const std::lock_guard<std::mutex> hold(counts_lock());
    return counts();
}

} // namespace loom::detail
