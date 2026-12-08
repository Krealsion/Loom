// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The StorageBroker: an ecosystem Weave (not host code), shipped as a .so and mounted
// out-of-process at the TCB tier with FsAccess::WriteScoped(storage_root), under role "storage".
// It holds the scoped disk capability for mods that have none, namespacing each mod's data by
// the STAMPED sender (host-stamped, unforgeable), keys hex-encoded into filenames so a hostile
// key cannot escape its subdir. Storage lasts ONE RUN of the host: the sender is the runtime
// WeaveId, a number every run counts again from 1, so a broker newly made empties its root
// before it serves anyone, and no mod is handed what an earlier run's holder of its number
// stored. Keeping data across runs needs a stable Weave identity to key it by.

#include "storage_protocol.hpp"

#include <zen/weave/weave.hpp>
#include <zen/kernel/export.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#include <sys/stat.h>

using namespace loom;
using namespace storage;

namespace {

// storage_root is bound at /scratch in the broker's view; the broker reaches only here, never
// the host filesystem.
constexpr const char* kRoot = "/scratch";

std::string hex_key(const std::string& key) {
    static const char* const hex = "0123456789abcdef";
    std::string out;
    out.reserve(key.size() * 2);
    for (char ch : key) {
        const unsigned char c = static_cast<unsigned char>(ch);
        out.push_back(hex[c >> 4]);
        out.push_back(hex[c & 0x0F]);
    }
    return out;
}

std::string sender_dir(loom::WeaveId sender) {
    return std::string(kRoot) + "/" + std::to_string(sender.value);
}

struct BrokerState {
    std::int64_t puts = 0; // a trivial in-memory index; the data is durable on disk
    /// Whether this run's broker has emptied its root. A reloaded or respawned broker is revived
    /// with its state, so this is false only in a broker newly made, which a run's first one is.
    bool emptied = false;
    ZEN_SHAPE(BrokerState, 1, ZEN_FIELD(puts), ZEN_FIELD(emptied));
};

class StorageBroker : public WeaveBase<StorageBroker, BrokerState, Accept<StoragePut, StorageGet>,
                                       Emit<StorageValue>> {
public:
    void on(const StoragePut& m, Mail& mail) {
        begin_run();
        const std::string dir = sender_dir(mail.sender()); // scoped by the STAMPED sender
        (void)::mkdir(dir.c_str(), 0700);                  // idempotent: the sender's keyspace
        const std::string path = dir + "/" + hex_key(m.key);
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(m.value.data()),
                  static_cast<std::streamsize>(m.value.size()));
        ++state_.puts;
    }

    void on(const StorageGet& m, Mail& mail) {
        begin_run();
        const std::string path = sender_dir(mail.sender()) + "/" + hex_key(m.key);
        loom::Bytes value;
        std::ifstream in(path, std::ios::binary);
        if (in) {
            std::ostringstream ss;
            ss << in.rdbuf();
            const std::string s = ss.str();
            value.assign(s.begin(), s.end());
        }
        mail.reply(StorageValue{std::move(value)}); // empty value = absent for this sender
    }

private:
    /// Empty the root once, before this run's first put or get is served: every file there was
    /// stored by an earlier run, under a sender's number this run hands to someone else.
    void begin_run() {
        if (state_.emptied) {
            return;
        }
        std::error_code ec;
        std::vector<std::filesystem::path> stored;
        for (std::filesystem::directory_iterator at(kRoot, ec), end; !ec && at != end;
             at.increment(ec)) {
            stored.push_back(at->path());
        }
        for (const std::filesystem::path& one : stored) {
            std::filesystem::remove_all(one, ec);
        }
        state_.emptied = true;
    }
};

} // namespace

ZEN_EXPORT_WEAVE(StorageBroker)
