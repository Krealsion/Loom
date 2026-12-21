// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// The host an example and a witness run weaves in: a bus, a kernel that trusts what it loads
// (this repository's own build output, and it says so), the kernel's control door, and the few
// verbs every run needs. A weave is loaded through the control door, as any host loads one, so
// it is activated as any loaded weave is.
#pragma once

#include <zen/kernel/admission.hpp>
#include <zen/kernel/control.hpp>
#include <zen/kernel/kernel.hpp>
#include <zen/serialize.hpp>
#include <zen/switchboard.hpp>
#include <zen/weave.hpp>

#include <cstdlib>
#include <map>
#include <memory>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX // Windows' min and max macros would rename std::min and std::max
#endif
#include <windows.h>
#undef LoadLibrary // Windows' macro, which would rename Loom's shape of that name
#endif

namespace example {

/// Where the control door's answers go: the last refusal's words, or the last result.
class Answers final
    : public loom::WeaveBase<Answers, loom::Ack, loom::Accept<loom::Refused, loom::Result>> {
public:
    void on(const loom::Refused& r, loom::Mail&) { last = r.reason; }
    void on(const loom::Result& r, loom::Mail&) { last = r.value; }
    std::string last;
};

class Host {
public:
    // argv[1] is the folder the weave libraries were built in. A weave named in `grants` is
    // admitted with that grant; every other one may say anything.
    Host(int argc, char** argv, std::map<std::string, loom::Grant> grants = {})
        : kernel(bus, policy(std::move(grants))),
          control(loom::mount_control(kernel, bus)) {
        auto answers = std::make_unique<Answers>();
        answers_ = answers.get();
        answers_id_ = bus.register_weave(std::move(answers), loom::Grant{});
        answers_->zen_set_self(answers_id_);
#if defined(_WIN32)
        // Nobody is here to close a loader's dialog: a refused image comes back as words.
        ::SetErrorMode(::GetErrorMode() | SEM_FAILCRITICALERRORS);
#endif
        if (argc < 2) {
            std::cerr << "usage: " << argv[0] << " <folder of the weave libraries>\n";
            std::exit(2);
        }
        folder_ = argv[1];
    }

    /// The path of the library a weave called `name` was built to.
    std::string library(const std::string& name) const {
#if defined(_WIN32)
        return folder_ + "/" + name + ".dll";
#else
        return folder_ + "/" + name + ".so";
#endif
    }

    /// Load the library at `path` as `name`, holding `roles`, made with `creation` (its JSON
    /// form, or empty for none); the weave's id, or an invalid one when the load was refused.
    loom::WeaveId try_load(const std::string& name, const std::string& path,
                           std::vector<std::string> roles = {}, std::string creation = {}) {
        answers_->last.clear();
        bus.send(control, loom::Message(loom::to_value(loom::LoadLibrary{name, path, std::move(roles),
                                                                         std::move(creation)}),
                                        {}, answers_id_));
        bus.drain_until_idle();
        return kernel.is_loaded(name) ? kernel.weave_id(name) : loom::WeaveId{};
    }

    /// As `try_load`, and a load that is refused ends the run, saying why.
    loom::WeaveId load(const std::string& name, const std::string& path,
                       std::vector<std::string> roles = {}, std::string creation = {}) {
        const loom::WeaveId id = try_load(name, path, std::move(roles), std::move(creation));
        if (!id.valid()) {
            std::cerr << "the load of '" << name << "' from " << path << " was refused: "
                      << answers_->last << "\n";
            std::exit(1);
        }
        return id;
    }

    /// The control door's words for the last load: the loaded weave's id, or why it was refused.
    const std::string& last_answer() const { return answers_->last; }

    /// The weave's state, admitted from its snapshot as `T`.
    template <class T>
    T state(loom::WeaveId id) {
        const std::string bytes = bus.snapshot_bytes(id);
        loom::Admission a = loom::admit(loom::parse(bytes), loom::schema_of<T>());
        if (!a.ok()) {
            throw std::runtime_error("a snapshot was not the state shape asked for: " +
                                     a.first_error().message());
        }
        return loom::from_value<T>(a.value());
    }

    loom::Switchboard bus;
    loom::Kernel kernel;
    loom::WeaveId control;

private:
    static loom::AdmissionPolicy policy(std::map<std::string, loom::Grant> grants) {
        loom::AdmissionPolicy trust = loom::trust_every_artifact("this repository's own build output");
        return [trust, grants = std::move(grants)](const loom::AdmissionRequest& req) {
            const auto named = grants.find(req.name);
            if (req.stage == loom::AdmissionStage::Open || named == grants.end()) {
                return trust(req);
            }
            return loom::AdmissionVerdict::admit(named->second, "a witness's own grant");
        };
    }

    std::string folder_;
    Answers* answers_ = nullptr;
    loom::WeaveId answers_id_{};
};

} // namespace example
