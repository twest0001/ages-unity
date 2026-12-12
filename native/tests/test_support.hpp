// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// CHECK macro and a counting malloc host for the core tests.
#ifndef AGES_TEST_SUPPORT_HPP
#define AGES_TEST_SUPPORT_HPP

#include <stdio.h>
#include <stdlib.h>

#include "ages/ages_abi.h"

#define CHECK(cond)                                                   \
    do {                                                              \
        if (!(cond)) {                                                \
            fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #cond); \
            exit(1);                                                  \
        }                                                             \
    } while (0)

struct TestHost {
    ages_space space = {};
    ages_host_api api = {};
    long live = 0;
    long allocs = 0;
    long fail_after = -1;  // allocations left before they start failing; -1 = never

    TestHost()
    {
        space.size = sizeof space;
        space.version = AGES_SPACE_VERSION;
        api.size = sizeof api;
        api.version = AGES_HOST_API_VERSION;
        api.user = this;
        api.space = &space;
        api.mem_alloc = alloc_fn;
        api.mem_free = free_fn;
    }
    static void* AGES_CALL alloc_fn(void* user, uint64_t size, uint64_t align, uint32_t)
    {
        TestHost* h = static_cast<TestHost*>(user);
        if (h->fail_after == 0) return nullptr;
        if (h->fail_after > 0) --h->fail_after;
        if (align > 16) return nullptr;
        void* p = malloc(static_cast<size_t>(size));
        if (p) ++h->live, ++h->allocs;
        return p;
    }
    static void AGES_CALL free_fn(void* user, void* ptr)
    {
        if (ptr) --static_cast<TestHost*>(user)->live;
        free(ptr);
    }
};

#endif
