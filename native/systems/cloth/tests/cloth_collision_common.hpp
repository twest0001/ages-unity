// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the cloth collision and self-collision tests: a malloc host, checks and
// a seeded random generator.
#ifndef AGES_CLOTH_COLLISION_TEST_COMMON_HPP
#define AGES_CLOTH_COLLISION_TEST_COMMON_HPP

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "ages/ages_plugin.h"

namespace test {

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                                            \
    do {                                                                                    \
        if (!(c)) {                                                                         \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
            ++test::g_failures;                                                             \
        }                                                                                   \
    } while (0)

inline void report(const char* name, int failures_before)
{
    printf("%s %s\n", g_failures == failures_before ? "AGES-PASS" : "AGES-FAIL", name);
    fflush(stdout);
}

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
    if (size > (1ull << 30)) return nullptr;
    unsigned char* raw = static_cast<unsigned char*>(malloc(static_cast<size_t>(size + align + sizeof(void*))));
    if (!raw) return nullptr;
    const uintptr_t p = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
    reinterpret_cast<void**>(p)[-1] = raw;
    ++g_live;
    return reinterpret_cast<void*>(p);
}

inline void AGES_CALL mem_free(void*, void* p)
{
    if (!p) return;
    --g_live;
    free(static_cast<void**>(p)[-1]);
}

inline void AGES_CALL log_line(void*, int32_t, const char* system, const char* message)
{
    printf("  [%s] %s\n", system, message);
}

// Runs the chunks in reverse order, so a result that depends on the order differs
// from the serial run.
inline void AGES_CALL reverse_for(void*, uint32_t count, uint32_t, ages_range_fn fn, void* fn_user)
{
    for (uint32_t i = count; i-- > 0;) {
        fn(fn_user, i, i + 1, 0);
    }
}

inline uint32_t AGES_CALL one_worker(void*) { return 1; }

inline const ages_host_api* host()
{
    static ages_host_api api = {};
    api.size = sizeof(api);
    api.version = AGES_HOST_API_VERSION;
    api.mem_alloc = mem_alloc;
    api.mem_free = mem_free;
    api.log = log_line;
    api.parallel_for = reverse_for;
    api.worker_count = one_worker;
    return &api;
}

struct Rng {
    uint64_t state;
    float unit()
    {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<float>(state >> 40) * (1.0f / 16777216.0f);
    }
    float range(float lo, float hi) { return lo + (hi - lo) * unit(); }
};

}  // namespace test

#endif
