// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Host and checks shared by track A's tests.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ages/ages_vt.h"
#include "ages/epic/ages_vt_epic.h"

namespace a_test {

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                                             \
    do {                                                                                     \
        if (!(c)) {                                                                          \
            if (a_test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
            ++a_test::g_failures;                                                            \
        }                                                                                    \
    } while (0)

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t, uint32_t)
{
    ++g_live;
    return malloc(size_t(size));   // malloc alignment covers the 8 bytes asked for
}
inline void AGES_CALL mem_free(void*, void* p)
{
    if (!p) return;
    --g_live;
    free(p);
}

inline ages_host_api host()
{
    ages_host_api h = {};
    h.size = sizeof(h);
    h.version = AGES_HOST_API_VERSION;
    h.mem_alloc = mem_alloc;
    h.mem_free = mem_free;
    return h;
}

inline int done(const char* name)
{
    CHECK(g_live == 0);
    printf("%s %s\n", g_failures ? "AGES-FAIL" : "AGES-PASS", name);
    return g_failures ? 1 : 0;
}

}  // namespace a_test
