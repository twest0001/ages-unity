// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The C++ runtime pieces ported code needs in a library linked with -nostdlib++:
// operator new/delete (routed to the host allocator) and __cxa_pure_virtual.
// Linked into the system libraries only, never into test executables. Hidden:
// nothing here is exported.
#include <new>

#include "ages/portcore/platform.hpp"
#include "ages/portcore/templates.hpp"

// Clang rejects a visibility that differs from <new>'s declarations; there the
// library's version script (exports.map) keeps these local.
#if defined(__clang__)
#define AGES_HIDDEN
#else
#define AGES_HIDDEN __attribute__((visibility("hidden")))
#endif

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wattributes"
#endif

AGES_HIDDEN void* operator new(std::size_t n) { return ages::portcore::mem_alloc(n, 16); }
AGES_HIDDEN void* operator new[](std::size_t n) { return ages::portcore::mem_alloc(n, 16); }
AGES_HIDDEN void* operator new(std::size_t n, std::align_val_t a) { return ages::portcore::mem_alloc(n, (size_t)a); }
AGES_HIDDEN void* operator new[](std::size_t n, std::align_val_t a) { return ages::portcore::mem_alloc(n, (size_t)a); }
AGES_HIDDEN void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return ages::portcore::mem_try_alloc(n, 16); }
AGES_HIDDEN void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return ages::portcore::mem_try_alloc(n, 16); }
AGES_HIDDEN void operator delete(void* p) noexcept { ages::portcore::mem_free(p); }
AGES_HIDDEN void operator delete[](void* p) noexcept { ages::portcore::mem_free(p); }
AGES_HIDDEN void operator delete(void* p, std::size_t) noexcept { ages::portcore::mem_free(p); }
AGES_HIDDEN void operator delete[](void* p, std::size_t) noexcept { ages::portcore::mem_free(p); }
AGES_HIDDEN void operator delete(void* p, std::align_val_t) noexcept { ages::portcore::mem_free(p); }
AGES_HIDDEN void operator delete[](void* p, std::align_val_t) noexcept { ages::portcore::mem_free(p); }
AGES_HIDDEN void operator delete(void* p, std::size_t, std::align_val_t) noexcept { ages::portcore::mem_free(p); }
AGES_HIDDEN void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { ages::portcore::mem_free(p); }
AGES_HIDDEN void operator delete(void* p, const std::nothrow_t&) noexcept { ages::portcore::mem_free(p); }
AGES_HIDDEN void operator delete[](void* p, const std::nothrow_t&) noexcept { ages::portcore::mem_free(p); }

extern "C" AGES_HIDDEN void __cxa_pure_virtual()
{
    ages::portcore::logf(AGES_LOG_ERROR, "portcore", "pure virtual call");
    __builtin_trap();
}
