// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The library links without the C++ runtime. Virtual destructors of the vendored classes name
// operator delete; every object of those classes is on the stack or owned by Detour's own
// allocator calls (dtAlloc), so nothing is ever deleted through it.
#include <new>
#include <stddef.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wattributes"
#endif
#if defined(__clang__)
#define NAV_HIDDEN
#else
#define NAV_HIDDEN __attribute__((visibility("hidden")))
#endif

NAV_HIDDEN void operator delete(void*) noexcept {}
NAV_HIDDEN void operator delete(void*, size_t) noexcept {}
