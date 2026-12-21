// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

// One weave library opened by the platform's loader and read through its descriptor alone, as a
// host reads it before it trusts anything: what `describe`, `describe_creation`, `policy` and
// `snapshot` write, and what `handle`, `revive` and `create_with` answer to bytes a witness
// chooses. No kernel and no bus: the slots are called directly.
#pragma once

#include <zen/kernel/abi.h>

#include <cstdint>
#include <stdexcept>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX // Windows' min and max macros would rename std::min and std::max
#endif
#include <windows.h>
#undef LoadLibrary
#else
#include <dlfcn.h>
#endif

namespace witness {

/// What a slot wrote to a sink.
struct Written {
    std::string bytes;
    ZenByteSink sink() { return ZenByteSink{this, &collect}; }
    static void collect(void* ctx, const std::uint8_t* data, std::size_t len) {
        static_cast<Written*>(ctx)->bytes.append(reinterpret_cast<const char*>(data), len);
    }
};

class Image {
public:
    explicit Image(const std::string& path) {
#if defined(_WIN32)
        // The loader takes the folder to search from a path written with backslashes only.
        std::string native = path;
        for (char& ch : native) {
            ch = ch == '/' ? '\\' : ch;
        }
        const int n = ::MultiByteToWideChar(CP_UTF8, 0, native.c_str(), -1, nullptr, 0);
        std::wstring wide(static_cast<std::size_t>(n), L'\0');
        ::MultiByteToWideChar(CP_UTF8, 0, native.c_str(), -1, wide.data(), n);
        // What the image needs is looked for beside it, as Loom's loader looks.
        handle_ = ::LoadLibraryExW(wide.c_str(), nullptr,
                                   LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (handle_ == nullptr) {
            throw std::runtime_error("could not open " + path + " (Windows error " +
                                     std::to_string(::GetLastError()) + ")");
        }
        auto entry = reinterpret_cast<const ZenWeaveAbi* (*)()>(
            reinterpret_cast<void*>(::GetProcAddress(handle_, "zen_weave_abi")));
#else
        handle_ = ::dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (handle_ == nullptr) {
            throw std::runtime_error("could not open " + path + ": " + ::dlerror());
        }
        auto entry = reinterpret_cast<const ZenWeaveAbi* (*)()>(::dlsym(handle_, "zen_weave_abi"));
#endif
        if (entry == nullptr) {
            throw std::runtime_error(path + " exports no zen_weave_abi");
        }
        abi = entry();
    }
    ~Image() {
#if defined(_WIN32)
        ::FreeLibrary(handle_);
#else
        ::dlclose(handle_);
#endif
    }
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;

    /// An instance made from nothing, and the words of a refusal.
    void* create(std::string* words = nullptr) const {
        Written w;
        void* i = abi->create(w.sink());
        if (words != nullptr) {
            *words = w.bytes;
        }
        return i;
    }
    /// An instance made with `value`'s bytes, and the words of a refusal.
    void* create_with(const std::string& value, std::string* words = nullptr) const {
        Written w;
        void* i = abi->create_with(w.sink(), reinterpret_cast<const std::uint8_t*>(value.data()),
                                   value.size());
        if (words != nullptr) {
            *words = w.bytes;
        }
        return i;
    }
    std::string describe(void* instance) const { return written(abi->describe, instance); }
    std::string snapshot(void* instance) const { return written(abi->snapshot, instance); }
    std::string policy(void* instance) const { return written(abi->policy, instance); }
    std::string describe_creation() const {
        Written w;
        if (abi->describe_creation(w.sink()) != ZEN_OK) {
            throw std::runtime_error("describe_creation failed");
        }
        return w.bytes;
    }
    ZenStatus handle(void* instance, const std::string& payload) const {
        ZenDelivery d{};
        d.size = sizeof(ZenDelivery);
        ZenHostApi host{};
        host.size = sizeof(ZenHostApi); // every door null: nothing a handler says goes anywhere
        return abi->handle(instance, &d, reinterpret_cast<const std::uint8_t*>(payload.data()),
                           payload.size(), &host);
    }
    ZenStatus revive(void* instance, const std::string& state) const {
        return abi->revive(instance, reinterpret_cast<const std::uint8_t*>(state.data()),
                           state.size());
    }
    void destroy(void* instance) const { abi->destroy(instance); }

    const ZenWeaveAbi* abi = nullptr;

private:
    static std::string written(ZenStatus (*slot)(void*, ZenByteSink), void* instance) {
        Written w;
        if (slot(instance, w.sink()) != ZEN_OK) {
            throw std::runtime_error("a slot that writes failed");
        }
        return w.bytes;
    }
#if defined(_WIN32)
    HMODULE handle_ = nullptr;
#else
    void* handle_ = nullptr;
#endif
};

} // namespace witness
