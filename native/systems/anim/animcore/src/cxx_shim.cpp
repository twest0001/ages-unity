// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The few C++ runtime symbols ACL's virtual classes name, so the libraries do not
// depend on libstdc++. Nothing in AGES calls them (no object is ever deleted
// through these classes). They behave like the default ones, because this object
// can also end up in a test program. The libraries do not export them.
#include <stdlib.h>

#include <new>

void operator delete(void* ptr) noexcept { free(ptr); }
void operator delete(void* ptr, std::size_t) noexcept { free(ptr); }

extern "C" void __cxa_pure_virtual() { __builtin_trap(); }
