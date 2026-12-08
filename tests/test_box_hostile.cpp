// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// What a module can cost its host, each bound met by a module written to pass it
// (LOOM_ENABLE_WASM). A weave built with Loom's own tools cannot say these: it writes each value
// to the host once, calls what its handler calls, and names the imports its tools name. So the
// module here is written by hand (weavelib/box_hostile.cpp), and the module files a case needs
// that no compiler would write are spelled byte by byte. Suite `box`, gate `box`. Each case reads
// the bound from the constant that owns it.
// docs/reference/capabilities.md#the-box-a-weave-built-as-a-webassembly-module

#include "held_stderr.hpp"
#include "switchboard_fixtures.hpp"
#include "weavelib/box_hostile_shapes.hpp"

#include "kernel/wasm_box.hpp" // the bounds' owners

#include <zen/kernel/kernel.hpp>
#include <zen/weave.hpp>

#include <doctest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

using namespace loom;
using namespace loom::detail;
using namespace sbfx;
using namespace box_hostile;

namespace {

const char* const kRole = "hostile";

bool has(const std::string& text, const std::string& words) {
    return text.find(words) != std::string::npos;
}

/// The words of a write past what the host holds of one entry, for a box bound to `bytes`.
std::string past_the_sinks(std::int64_t bytes) {
    return "the module wrote more to the host's sinks in one entry than the host holds (" +
           std::to_string(bytes) + " bytes)";
}

/// The grant a hostile module is loaded with where a case has it call its own function.
Grant calling_itself() { return Grant{}.allow_any().allow_call(kRole, "HostileWork", 1); }

/// The hostile module, boxed and holding `kRole`, and a native asker: what it answered, and how
/// many of its deliveries failed.
struct Hostile {
    Switchboard bus;
    Kernel kernel{bus, fixture_admission()};
    LoadResult box;
    Registered asker{};
    std::vector<HostileAnswer> answers;
    std::size_t failed = 0;

    explicit Hostile(const Grant& grant = Grant{}.allow_any()) {
        box = kernel.load("box", ZEN_BOX_HOSTILE, kRole, grant);
        asker = register_probe(bus, {schema_of<HostileAnswer>()});
        asker.weave->on_handle = [this](const Message& in, Bus&, ProbeWeave&) {
            answers.push_back(from_value<HostileAnswer>(in.payload));
        };
        bus.add_observer([this](const BusEvent& ev) {
            if (ev.kind == EventKind::HandlerFailed && ev.target == box.id) {
                ++failed;
            }
        });
    }
    Hostile(const Hostile&) = delete;
    Hostile& operator=(const Hostile&) = delete;

    /// One ask, sent as the asker, delivered and settled.
    void ask(std::int64_t act, std::int64_t size = 0, const std::string& role = "",
             std::int64_t work = 0) {
        bus.send_as(asker.id, box.id, Message(to_value(HostileAsk{act, size, role, work}),
                                              WeaveId{}, WeaveId{}, 7));
        bus.drain_until_idle();
    }
    /// The same, with what the box said on the host's standard error meanwhile.
    std::string ask_heard(std::int64_t act, std::int64_t size = 0, const std::string& role = "",
                          std::int64_t work = 0) {
        HeldStderr held;
        ask(act, size, role, work);
        return held.take();
    }
    std::string containment() const { return kernel.containment("box"); }
};

/// A native weave whose handler does what the case hands it.
class NativeCaller final : public WeaveBase<NativeCaller, HostileState, Accept<HostileAsk>> {
public:
    explicit NativeCaller(std::function<void(Mail&)> act) : act_(std::move(act)) {}
    void on(const HostileAsk&, Mail& mail) { act_(mail); }

private:
    std::function<void(Mail&)> act_;
};

/// One call of the hostile module's function from a native weave: the function's store is then
/// an entry of its own.
Called<HostileDone> call_work(Switchboard& bus, const HostileWork& work) {
    std::optional<Called<HostileDone>> got;
    auto caller = std::make_unique<NativeCaller>(
        [&](Mail& mail) { got.emplace(mail.call<HostileDone>(kRole, work)); });
    NativeCaller* raw = caller.get();
    const WeaveId id =
        bus.register_weave(std::move(caller), Grant{}.allow_call(kRole, "HostileWork", 1));
    raw->zen_set_self(id);
    bus.send(id, Message(to_value(HostileAsk{})));
    bus.drain_until_idle();
    bus.unregister_weave(id);
    return std::move(*got);
}

// ---- module files no compiler writes ------------------------------------------------------------

/// A file under the system's temporary directory, removed with this.
class ModuleFile {
public:
    explicit ModuleFile(const std::string& name) {
        static int made = 0;
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() /
                ("zen-box-" + std::to_string(now) + "-" + std::to_string(++made) + "-" + name);
    }
    ModuleFile(const ModuleFile&) = delete;
    ModuleFile& operator=(const ModuleFile&) = delete;
    ~ModuleFile() {
        std::error_code ec;
        std::filesystem::remove(path_, ec);
    }

    void append(std::string_view bytes) {
        std::ofstream out(path_, std::ios::binary | std::ios::app);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    std::string path() const { return path_.string(); }

private:
    std::filesystem::path path_;
};

/// An unsigned number as a WebAssembly module writes it (LEB128).
std::string number(std::uint32_t v) {
    std::string out;
    do {
        const auto low = static_cast<char>(v & 0x7f);
        v >>= 7;
        out += static_cast<char>(v != 0 ? low | 0x80 : low);
    } while (v != 0);
    return out;
}

std::string named(std::string_view name) {
    return number(static_cast<std::uint32_t>(name.size())) + std::string(name);
}

std::string section(char id, const std::string& body) {
    return id + number(static_cast<std::uint32_t>(body.size())) + body;
}

/// One import of a function of the module's only type.
std::string function_import(std::string_view module, std::string_view name) {
    return named(module) + named(name) + '\x00' + number(0);
}

/// One import of a memory of at least one page.
std::string memory_import(std::string_view module, std::string_view name) {
    return named(module) + named(name) + '\x02' + '\x00' + number(1);
}

/// A whole module: one type, a function of nothing to nothing, and `imports`, each spelled by
/// one of the two above. It has no code, so only its imports are there to judge.
std::string module_importing(const std::vector<std::string>& imports) {
    static constexpr std::string_view kCoreModule("\x00"
                                                  "asm\x01\x00\x00\x00",
                                                  8);
    const std::string type = number(1) + '\x60' + number(0) + number(0);
    std::string all = number(static_cast<std::uint32_t>(imports.size()));
    for (const std::string& one : imports) {
        all += one;
    }
    return std::string(kCoreModule) + section('\x01', type) + section('\x02', all);
}

/// What the kernel says of loading the module at `path`, and what the load compiled.
struct LoadRefused {
    LoadResult load;
    std::uint64_t compiled = 0;
    std::uint64_t stores = 0;
};

LoadRefused load_refused(const std::string& path) {
    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    const KernelLifetimeCounts before = kernel_lifetime_counts();
    LoadRefused out;
    out.load = kernel.load("m", path);
    const KernelLifetimeCounts after = kernel_lifetime_counts();
    out.compiled = after.modules_compiled - before.modules_compiled;
    out.stores = after.stores_opened - before.stores_opened;
    return out;
}

} // namespace

TEST_SUITE("box") {

// ---- what the host copies out of a module -------------------------------------------------------

TEST_CASE("a snapshot that writes past its box's memory bound traps the instance, in words, and "
          "the weave goes on from the state before it") {
    Hostile h;
    REQUIRE_MESSAGE(h.box.ok, h.box.error);
    h.ask(kCount);
    REQUIRE(h.answers.size() == 1);
    // The flood alone is the whole bound, so the state the snapshot writes after it is past it.
    const std::string said = h.ask_heard(kFloodSnapshot, kBoxDefaultMemoryBytes);
    CAPTURE(said);
    // The delivery itself completed and answered; it is the snapshot after it that trapped.
    CHECK(h.answers.size() == 2);
    CHECK(h.failed == 0);
    CHECK(count_of(said, past_the_sinks(kBoxDefaultMemoryBytes)) == 1);
    CHECK(has(h.containment(), " reloads after a trap: 1 of "));
    h.ask(kCount);
    REQUIRE(h.answers.size() == 3);
    CHECK(h.answers.back().count == 2); // the first ask's state, and this ask
}

TEST_CASE("each entry's writes are counted from nothing: snapshots that together pass the bound "
          "are each taken") {
    Hostile h;
    REQUIRE_MESSAGE(h.box.ok, h.box.error);
    // Three snapshots of half the bound: any two of them, counted as one entry's, would pass it.
    for (int entry = 0; entry < 3; ++entry) {
        h.ask(kFloodSnapshot, kBoxDefaultMemoryBytes / 2);
    }
    h.ask(kCount);
    CHECK(h.answers.size() == 4);
    CHECK(h.failed == 0);
    CHECK(has(h.containment(), " reloads after a trap: 0 of "));
}

TEST_CASE("a function's answer may fill what the host holds of one entry, and one byte more ends "
          "the function in words") {
    Hostile h;
    REQUIRE_MESSAGE(h.box.ok, h.box.error);
    // A function's store is held to the box's default memory, whatever its weave's grant.
    const std::int64_t bound = kBoxDefaultMemoryBytes;
    // Exactly the bound: the function runs to its end, and what it wrote is judged as an
    // answer, which that many zero bytes are not.
    const Called<HostileDone> full = call_work(h.bus, {kWriteAnswer, bound});
    CHECK(full.refusal() == CallRefusal::AnswerRefused);
    const Called<HostileDone> over = call_work(h.bus, {kWriteAnswer, bound + 1});
    CAPTURE(over.words());
    CHECK(over.refusal() == CallRefusal::Failed);
    CHECK(has(over.words(), "the function trapped: "));
    CHECK(has(over.words(), past_the_sinks(bound)));
    // The function is there for the next call, and its weave was never touched.
    const Called<HostileDone> next = call_work(h.bus, {kAdd, 41});
    REQUIRE_MESSAGE(next, name_of(next.refusal()), " ", next.words());
    CHECK(next->n == 42);
    CHECK(h.bus.alive(h.box.id));
    CHECK(has(h.containment(), " reloads after a trap: 0 of "));
}

TEST_CASE("a function's words are held to the same bound as its answer") {
    Hostile h;
    REQUIRE_MESSAGE(h.box.ok, h.box.error);
    const Called<HostileDone> some = call_work(h.bus, {kWriteWords, 1000});
    CHECK(some.refusal() == CallRefusal::Failed);
    CHECK(some.words().size() == 1000); // under the bound, a failure's words arrive whole
    const Called<HostileDone> over = call_work(h.bus, {kWriteWords, kBoxDefaultMemoryBytes + 1});
    CAPTURE(over.words().size());
    CHECK(over.refusal() == CallRefusal::Failed);
    CHECK(has(over.words(), past_the_sinks(kBoxDefaultMemoryBytes)));
}

TEST_CASE("a making that writes past the bound is refused in the box's words, and its store is "
          "closed") {
    Switchboard bus;
    Kernel kernel(bus, fixture_admission());
    const KernelLifetimeCounts before = kernel_lifetime_counts();
    const LoadResult lr = kernel.load("m", ZEN_BOX_HOSTILE_MAKING);
    const KernelLifetimeCounts after = kernel_lifetime_counts();
    CAPTURE(lr.error);
    CHECK_FALSE(lr.ok);
    CHECK(has(lr.error, "the module trapped while making its weave"));
    CHECK(has(lr.error, past_the_sinks(kBoxDefaultMemoryBytes)));
    CHECK(after.stores_opened - before.stores_opened == after.stores_closed - before.stores_closed);
    CHECK(after.instances_created == before.instances_created);
}

TEST_CASE("words longer than a calling box may hold are not kept for it, and its entry traps") {
    ResourceLimits small;
    small.memory_bytes = std::int64_t{16} << 20;
    Hostile h(calling_itself().with_resources(small));
    REQUIRE_MESSAGE(h.box.ok, h.box.error);
    // Its function runs in a store of the box's default memory, which is more than this box's
    // own: so the function can write words that its caller could never be handed.
    REQUIRE(small.memory_bytes < kBoxDefaultMemoryBytes);
    h.ask(kCallOnce, 1000, kRole, kWriteWords);
    REQUIRE(h.answers.size() == 1);
    CHECK(h.answers.back().refusal == static_cast<std::int64_t>(CallRefusal::Failed));
    CHECK(h.answers.back().words.size() == kWordsKept);
    const std::string said = h.ask_heard(kCallOnce, small.memory_bytes + 1, kRole, kWriteWords);
    CAPTURE(said);
    CHECK(h.failed == 1);
    CHECK(h.answers.size() == 1);
    CHECK(has(said, "a reading is larger than the module may hold (" +
                        std::to_string(small.memory_bytes) + " bytes)"));
    h.ask(kCount);
    REQUIRE(h.answers.size() == 2);
    CHECK(h.answers.back().count == 2);
}

// ---- what one entry costs in calls and in time --------------------------------------------------

TEST_CASE("a function a boxed weave calls runs on that entry's own steps: one that never returns "
          "ends its caller's delivery with it") {
    Hostile h(calling_itself());
    REQUIRE_MESSAGE(h.box.ok, h.box.error);
    h.ask(kCount);
    REQUIRE(h.answers.size() == 1);
    // Three calls asked: the first spends every step the entry has, so the entry ends there. A
    // function on steps of its own would fail alone, three times, and its caller would answer.
    h.ask(kCalls, 3, kRole, kSpin);
    CHECK(h.failed == 1);
    CHECK(h.answers.size() == 1);
    CHECK(has(h.containment(), " reloads after a trap: 1 of "));
    h.ask(kCount);
    REQUIRE(h.answers.size() == 2);
    CHECK(h.answers.back().count == 2);
}

TEST_CASE("an entry and the functions it calls spend one entry's steps between them: two calls "
          "that each need more than half end the delivery") {
    Hostile h(calling_itself());
    REQUIRE_MESSAGE(h.box.ok, h.box.error);
    // How far the function counts on one entry's steps, measured here and written nowhere:
    // called by native code its run is an entry of its own, so the largest count it finishes is
    // what an entry buys. Found by doubling, then narrowed to within a sixty-fourth.
    const auto finishes = [&h](std::int64_t count) {
        return static_cast<bool>(call_work(h.bus, {kBurn, count}));
    };
    std::int64_t most = std::int64_t{1} << 16;
    REQUIRE(finishes(most));
    while (finishes(most * 2)) {
        most *= 2;
        REQUIRE(most < (std::int64_t{1} << 40));
    }
    for (std::int64_t more = most / 2; more >= most / 64; more /= 2) {
        if (finishes(most + more)) {
            most += more;
        }
    }
    // Five eighths of that: one call fits in what the weave's entry has left, and two do not.
    const std::int64_t count = most / 8 * 5;
    h.ask(kCallOnce, count, kRole, kBurn);
    REQUIRE(h.answers.size() == 1);
    CHECK(h.answers.back().answered == 1);
    h.ask(kCallTwice, count, kRole, kBurn);
    CHECK(h.failed == 1);
    CHECK(h.answers.size() == 1);
    CHECK(has(h.containment(), " reloads after a trap: 1 of "));
}

TEST_CASE("an entry gets back the steps its functions left: a hundred calls in one delivery are "
          "all answered") {
    Hostile h(calling_itself());
    REQUIRE_MESSAGE(h.box.ok, h.box.error);
    h.ask(kCalls, 100, kRole, kAdd);
    REQUIRE(h.answers.size() == 1);
    CHECK(h.answers.back().answered == 100);
    CHECK(h.answers.back().refusal == static_cast<std::int64_t>(CallRefusal::None));
    CHECK(h.failed == 0);
}

TEST_CASE("an entry that asks a door again and again is ended on the host's clock, in words") {
    Hostile h;
    REQUIRE_MESSAGE(h.box.ok, h.box.error);
    h.ask(kCount);
    const auto started = std::chrono::steady_clock::now();
    const std::string said = h.ask_heard(kDoors);
    const auto took = std::chrono::steady_clock::now() - started;
    CAPTURE(said);
    CHECK(h.failed == 1);
    CHECK(h.answers.size() == 1);
    // Each ask of the door costs the module a step and the host far more than a step's time, so
    // the entry's steps would last many times its time.
    CHECK(count_of(said, "the module ran past one entry's time (" +
                             std::to_string(kBoxEntryMilliseconds) + " ms)") == 1);
    CHECK(took >= std::chrono::milliseconds(kBoxEntryMilliseconds));
    CHECK(took < std::chrono::seconds(30));
    h.ask(kCount);
    REQUIRE(h.answers.size() == 2);
    CHECK(h.answers.back().count == 2);
}

// ---- the reload budget --------------------------------------------------------------------------

TEST_CASE("a box gives no more reloads than kBoxMaxReloads, whatever its weave's policy names") {
    Hostile h;
    REQUIRE_MESSAGE(h.box.ok, h.box.error);
    REQUIRE(kMaxReloads > kBoxMaxReloads);
    const std::string most = std::to_string(kBoxMaxReloads);
    CHECK(has(h.containment(), " reloads after a trap: 0 of " + most +
                                   " spent (a box's most: its weave's policy names more)."));
    HeldStderr quiet; // each trap is a line there, and none is this case's to read
    for (std::int64_t reload = 1; reload <= kBoxMaxReloads; ++reload) {
        h.ask(kTrap);
        h.ask(kCount);
        CAPTURE(reload);
        REQUIRE(h.answers.size() == static_cast<std::size_t>(reload));
    }
    h.ask(kTrap);
    h.ask(kCount);
    (void)quiet.take();
    CHECK(h.answers.size() == static_cast<std::size_t>(kBoxMaxReloads));
    CHECK(has(h.containment(),
              "; quarantined: dead after a trap, " + most + " of " + most + " reload(s) spent."));
}

// ---- what is judged before a module is compiled -------------------------------------------------

TEST_CASE("a module file one byte past kBoxMaxModuleBytes is refused before it is compiled") {
    // A module's first eight bytes, by which the kernel knows the file is one, and zeros after.
    ModuleFile file("large.wasm");
    std::string piece(std::size_t{1} << 20, '\0');
    piece.replace(0, 8, module_importing({}).substr(0, 8));
    for (std::size_t written = 0; written < kBoxMaxModuleBytes; written += piece.size()) {
        file.append(piece);
    }
    REQUIRE(std::filesystem::file_size(file.path()) == kBoxMaxModuleBytes);
    // At the bound the file is read whole and handed on: it is the compiler that refuses it.
    const LoadRefused full = load_refused(file.path());
    CAPTURE(full.load.error);
    CHECK_FALSE(full.load.ok);
    CHECK(has(full.load.error, "the module did not compile"));
    file.append(std::string_view("\0", 1));
    const LoadRefused over = load_refused(file.path());
    CAPTURE(over.load.error);
    CHECK_FALSE(over.load.ok);
    CHECK(has(over.load.error, "the module is larger than a box opens (" +
                                   std::to_string(kBoxMaxModuleBytes) + " bytes)"));
    CHECK(over.compiled == 0);
}

TEST_CASE("a module importing what a box never grants is refused before it is compiled") {
    for (const char* path : {ZEN_BOX_PROBE_PATH_OPEN, ZEN_BOX_PROBE_ENV}) {
        CAPTURE(path);
        const LoadRefused r = load_refused(path);
        CHECK_FALSE(r.load.ok);
        CHECK(has(r.load.error, "the module imports what a box never grants: "));
        CHECK(r.compiled == 0);
        CHECK(r.stores == 0);
    }
}

TEST_CASE("a refusal names kBoxImportsNamed of the imports a box never grants, and counts the "
          "rest") {
    std::vector<std::string> imports;
    std::string first;
    for (std::size_t i = 0; i < kBoxImportsNamed + 2; ++i) {
        const std::string name = "i" + std::to_string(i);
        imports.push_back(function_import("far", name));
        if (i < kBoxImportsNamed) {
            first += (i == 0 ? "far." : ", far.") + name;
        }
    }
    imports.push_back(function_import("zen_host", "answer")); // the box's own: never counted
    ModuleFile file("many.wasm");
    file.append(module_importing(imports));
    const LoadRefused r = load_refused(file.path());
    CHECK_FALSE(r.load.ok);
    CHECK(r.load.error.ends_with("the module imports what a box never grants: " + first +
                                 " and 2 more"));
    CHECK(r.compiled == 0);
}

TEST_CASE("an import that is no function is refused, whatever its name") {
    ModuleFile file("memory.wasm");
    file.append(module_importing({memory_import("zen_host", "send")}));
    const LoadRefused r = load_refused(file.path());
    CHECK_FALSE(r.load.ok);
    CHECK(r.load.error.ends_with(
        "the module imports what a box never grants: zen_host.send (not a function)"));
    CHECK(r.compiled == 0);
    CHECK(r.stores == 0);
}

TEST_CASE("an import's name reaches the refusal with its control bytes spelled out") {
    ModuleFile file("named.wasm");
    file.append(module_importing({function_import("e\nv", "x\x1b[2J\\y")}));
    const LoadRefused r = load_refused(file.path());
    CHECK_FALSE(r.load.ok);
    CHECK(r.load.error.ends_with(
        "the module imports what a box never grants: e\\nv.x\\x1b[2J\\\\y"));
    CHECK(r.compiled == 0);
}

// ---- what a module says on the host's standard error --------------------------------------------

TEST_CASE("what a module writes to its standard error is said on one line, every byte outside "
          "printable ASCII spelled out") {
    Hostile h;
    REQUIRE_MESSAGE(h.box.ok, h.box.error);
    const std::string said = h.ask_heard(kControls);
    // The module wrote a line break, the box's own prefix, an escape sequence, a backslash and
    // a byte past ASCII: `kControlBytes`.
    CHECK(said == "[loom box] the module wrote: one\\n[loom box] forged\\x1b[2J\\\\two\\xff\n");
    CHECK(h.failed == 0);
}

TEST_CASE("a trap's words, which name the module's own functions, are said on one line") {
    Hostile h;
    REQUIRE_MESSAGE(h.box.ok, h.box.error);
    const std::string said = h.ask_heard(kTrap);
    CAPTURE(said);
    CHECK(h.failed == 1);
    CHECK(said.rfind("[loom box] reload 1 of ", 0) == 0);
    // The cause before the stack, whose length is the module's to choose.
    REQUIRE(has(said, "unreachable"));
    REQUIRE(has(said, "backtrace"));
    CHECK(said.find("unreachable") < said.find("backtrace"));
    CHECK(count_of(said, "\n") == 1);
    CHECK(said.back() == '\n');
    CHECK(said.size() <= kBoxLogBytes * 4 + 256); // the runtime's words are cut at kBoxLogBytes
}

} // TEST_SUITE("box")
