// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages::Host: the host services of ages_abi.h, as used inside a library.
#ifndef AGES_CORE_HOST_HPP
#define AGES_CORE_HOST_HPP

#include <new>
#include <stdarg.h>
#include <stdint.h>

#include "ages/ages_abi.h"

#if defined(__MINGW32__) && !defined(__clang__)
#define AGES_PRINTF_ATTR(fmt, args) __attribute__((format(gnu_printf, fmt, args)))
#else
#define AGES_PRINTF_ATTR(fmt, args) __attribute__((format(printf, fmt, args)))
#endif

namespace ages {

// A copyable view of the host API. The ages_host_api must outlive every copy
// (the loader guarantees that for the pointer passed to init()).
class Host {
public:
    Host() : api_(nullptr) {}
    explicit Host(const ages_host_api* api) : api_(api) {}

    bool ok() const { return api_ != nullptr; }
    const ages_host_api* api() const { return api_; }
    const ages_space& space() const { return *api_->space; }
    // MAIN and OBJECT calls may use parallel_for per frame (ages_abi.h).
    bool frame_parallel() const
    {
        return api_->size >= sizeof(ages_host_api) && (api_->flags & AGES_HOST_FLAG_FRAME_PARALLEL) != 0;
    }

    // Returns nullptr on failure or when size is 0. `align` is a power of two.
    void* alloc_bytes(uint64_t size, uint64_t align, uint32_t tag = AGES_MEM_GENERAL) const;
    void free(void* ptr) const;  // nullptr is allowed

    // Uninitialised storage for `count` objects of T; checks the multiplication.
    template <class T>
    T* alloc(uint64_t count, uint32_t tag = AGES_MEM_GENERAL) const
    {
        if (count > UINT64_MAX / sizeof(T)) return nullptr;
        return static_cast<T*>(alloc_bytes(count * sizeof(T), alignof(T), tag));
    }

    // Construct / destroy one object (for contexts and worlds that hold Arrays).
    template <class T, class... Args>
    T* create(Args&&... args) const
    {
        void* p = alloc_bytes(sizeof(T), alignof(T), AGES_MEM_STATE);
        return p ? ::new (p) T(static_cast<Args&&>(args)...) : nullptr;
    }
    template <class T>
    void destroy(T* object) const
    {
        if (!object) return;
        object->~T();
        free(object);
    }

    // Formats into a 512-byte stack buffer (longer messages are cut).
    void logf(int32_t level, const char* system, const char* fmt, ...) const AGES_PRINTF_ATTR(4, 5);
    void vlogf(int32_t level, const char* system, const char* fmt, va_list args) const AGES_PRINTF_ATTR(4, 0);

private:
    const ages_host_api* api_;
};

}  // namespace ages

#endif
