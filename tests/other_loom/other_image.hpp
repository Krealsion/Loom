// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#ifndef ZEN_TEST_OTHER_IMAGE_HPP
#define ZEN_TEST_OTHER_IMAGE_HPP

// The other copy of Loom (other_loom.h) as a case holds it: its library, a bus and a Kernel of it,
// and a door between two copies that says what a case wants said.

#include "other_loom.h"

#include <zen/gate.hpp>
#include <zen/serialize.hpp>

#include <doctest.h>

#include <cstdint>
#include <functional>
#include <string>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace other_loom {

/// The library with the other copy of Loom, open while a case holds it.
class OtherImage {
public:
    OtherImage() {
#if defined(_WIN32)
        library_ = ::LoadLibraryA(ZEN_TEST_OTHER_LOOM);
        REQUIRE(library_ != nullptr);
        const auto get = reinterpret_cast<OtherLoomFn>(
            reinterpret_cast<void*>(::GetProcAddress(library_, "zen_test_other_loom")));
#else
        library_ = ::dlopen(ZEN_TEST_OTHER_LOOM, RTLD_NOW | RTLD_LOCAL);
        REQUIRE_MESSAGE(library_ != nullptr, ::dlerror());
        const auto get = reinterpret_cast<OtherLoomFn>(::dlsym(library_, "zen_test_other_loom"));
#endif
        REQUIRE(get != nullptr);
        api = get();
    }
    ~OtherImage() { close(); }
    OtherImage(const OtherImage&) = delete;
    OtherImage& operator=(const OtherImage&) = delete;

    void close() {
        if (library_ != nullptr) {
#if defined(_WIN32)
            ::FreeLibrary(library_);
#else
            ::dlclose(library_);
#endif
        }
        library_ = nullptr;
        api = nullptr;
    }

    const OtherLoomApi* api = nullptr;

private:
#if defined(_WIN32)
    HMODULE library_ = nullptr;
#else
    void* library_ = nullptr;
#endif
};

/// A bus and a Kernel of the other copy.
class Other {
public:
    explicit Other(OtherImage& image, int speaks = 1) : api(image.api), o(api->make(speaks)) {}
    ~Other() { gone(); }
    Other(const Other&) = delete;
    Other& operator=(const Other&) = delete;
    void gone() {
        if (o != nullptr) {
            api->drop(o);
        }
        o = nullptr;
    }

    std::string offer() const { return said([this](OtherWords* w) { api->offer(o, w); }); }
    /// "" when it took it, else why not.
    std::string adopts(const ZenHandOver* door) const {
        OtherWords why{};
        return api->adopt(o, door, &why) != 0 ? std::string() : std::string(why.text);
    }
    void loads_at_three(const char* name = "t") const {
        OtherWords why{};
        REQUIRE_MESSAGE(api->load(o, name, ZEN_SO_WEAVE, "counter", &why) != 0, why.text);
        for (int i = 0; i < 3; ++i) {
            api->ping(o, name, 1);
        }
        api->turn(o);
        REQUIRE(api->count(o, name) == 3);
    }
    const ZenHandOver* releases(const std::string& offer, bool copy = false,
                                std::string* why = nullptr) const {
        OtherWords words{};
        const ZenHandOver* door = api->release(o, "t", offer.c_str(), copy ? 1 : 0, &words);
        if (why != nullptr) {
            *why = words.text;
        } else {
            REQUIRE_MESSAGE(door != nullptr, words.text);
        }
        return door;
    }
    static std::string said(const std::function<void(OtherWords*)>& ask) {
        OtherWords w{};
        ask(&w);
        return w.text;
    }

    const OtherLoomApi* api;
    OtherLoom* o;
};

inline bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

/// A door that answers from another one, with what a case puts in its place.
struct Forged {
    ZenHandOver door{};
    const ZenHandOver* real = nullptr;
    std::function<std::string(std::string)> release; ///< the release's bytes, changed
    std::function<std::string(std::string)> waiting;
    std::function<void(ZenRunningWeave*)> running;
    std::function<std::string(std::string)> beside; ///< what it says of a box, changed
    std::function<std::string(std::string)> memory; ///< and the box's memory
    std::string refuses_take; ///< words, instead of letting go
    int opened = 0;
    int taken = 0;
    std::string asked_with; ///< the number it was last named

    explicit Forged(const ZenHandOver* from) : door(*from), real(from) {
        door.ctx = this;
        door.open = [](void* ctx, const char* number, ZenRunningWeave* at, ZenByteSink out,
                       ZenByteSink why) {
            auto* self = static_cast<Forged*>(ctx);
            ++self->opened;
            self->asked_with = number;
            std::string bytes;
            const ZenStatus st = self->real->open(self->real->ctx, number, at,
                                                  ZenByteSink{&bytes, &keep}, why);
            if (st == ZEN_OK) {
                write(out, self->release ? self->release(bytes) : bytes);
                if (self->running) {
                    self->running(at);
                }
            }
            return st;
        };
        door.take = [](void* ctx, const char* number, std::uint64_t to, const char* loom,
                       const char* where, ZenByteSink out, ZenByteSink why) {
            auto* self = static_cast<Forged*>(ctx);
            ++self->taken;
            if (!self->refuses_take.empty()) {
                write(why, self->refuses_take);
                return static_cast<ZenStatus>(ZEN_ERR_REFUSED);
            }
            std::string bytes;
            const ZenStatus st = self->real->take(self->real->ctx, number, to, loom, where,
                                                  ZenByteSink{&bytes, &keep}, why);
            if (st == ZEN_OK) {
                write(out, self->waiting ? self->waiting(bytes) : bytes);
            }
            return st;
        };
        door.box = [](void* ctx, const char* number, ZenByteSink out, ZenByteSink held,
                      ZenByteSink why) {
            auto* self = static_cast<Forged*>(ctx);
            std::string bytes;
            std::string all;
            const ZenStatus st = self->real->box(self->real->ctx, number,
                                                 ZenByteSink{&bytes, &keep},
                                                 ZenByteSink{&all, &keep}, why);
            if (st == ZEN_OK) {
                write(out, self->beside ? self->beside(bytes) : bytes);
                write(held, self->memory ? self->memory(all) : all);
            }
            return st;
        };
    }

    static void keep(void* ctx, const std::uint8_t* data, std::size_t len) {
        static_cast<std::string*>(ctx)->append(reinterpret_cast<const char*>(data), len);
    }
    static void write(ZenByteSink out, const std::string& bytes) {
        out.write(out.ctx, reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
    }
};

/// A release's bytes with one field put another way: the shape is spelled out here on purpose, so
/// a drift in the kernel's own definition of what crosses is a red case and not a silent one.
inline std::string with_field(const std::string& bytes, const char* field,
                              loom::Cell value) {
    using namespace loom;
    static const auto shape =
        SchemaBuilder("loom.kernel.HandOverRelease", 1)
            .field("name", Kind::Text)
            .field("kind", Kind::Text)
            .field("path", Kind::Text)
            .list("roles", type_of(Kind::Text))
            .field("giver", Kind::Text)
            .field("loom", Kind::Text)
            .field("made_with", Kind::Bytes)
            .field("state", Kind::Bytes)
            .field("boxed", Kind::Bool)
            .build();
    Admission a = admit(parse(bytes), shape);
    REQUIRE_MESSAGE(a.ok(), a.first_error().message());
    Value v = std::move(a).value();
    v.set(field, std::move(value));
    return serialize(v);
}

} // namespace other_loom

#endif // ZEN_TEST_OTHER_IMAGE_HPP
