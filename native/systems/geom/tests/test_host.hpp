// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A host for the geom tests: counting allocator, log to stderr, and an optional
// 4-thread parallel_for.
#ifndef AGES_GEOM_TEST_HOST_HPP
#define AGES_GEOM_TEST_HOST_HPP

#ifdef _WIN32
#include <malloc.h>
#endif
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

#include "ages/ages_abi.h"

struct TestHost {
    ages_host_api api{};
    ages_space space{};
    std::atomic<int64_t> live{0};
    std::atomic<uint64_t> total_allocs{0};
    std::atomic<uint64_t> parallel_calls{0};
    std::atomic<int> errors_logged{0};
    bool quiet = false;

    explicit TestHost(int threads = 0)
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        space.up = {0, 1, 0};
        space.forward = {0, 0, 1};
        space.right = {1, 0, 0};
        space.handedness = AGES_HANDED_LEFT;
        space.meters_per_unit = 1.0f;
        api.size = sizeof(api);
        api.version = AGES_HOST_API_VERSION;
        api.user = this;
        api.space = &space;
        api.mem_alloc = [](void* u, uint64_t size, uint64_t align, uint32_t) -> void* {
            auto* h = static_cast<TestHost*>(u);
            if (align < 16) align = 16;
            const uint64_t rounded = (size + align - 1) / align * align;
            #ifdef _WIN32
            void* p = _aligned_malloc(rounded ? rounded : align, align);
#else
            void* p = std::aligned_alloc(align, rounded ? rounded : align);
#endif
            if (p) {
                h->live.fetch_add(1);
                h->total_allocs.fetch_add(1);
            }
            return p;
        };
        api.mem_free = [](void* u, void* p) {
            if (!p) return;
            static_cast<TestHost*>(u)->live.fetch_sub(1);
#ifdef _WIN32
            _aligned_free(p);
#else
            std::free(p);
#endif
        };
        api.log = [](void* u, int32_t level, const char* system, const char* message) {
            auto* h = static_cast<TestHost*>(u);
            if (level >= AGES_LOG_ERROR) h->errors_logged.fetch_add(1);
            if (!h->quiet && level >= AGES_LOG_WARN) std::fprintf(stderr, "[%s] %s\n", system, message);
        };
        api.worker_count = [](void*) -> uint32_t { return 4; };
        api.time_ns = [](void*) -> uint64_t {
            return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
                       std::chrono::steady_clock::now().time_since_epoch())
                .count();
        };
        if (threads > 0) {
            api.parallel_for = [](void* u, uint32_t count, uint32_t grain, ages_range_fn fn, void* fn_user) {
                auto* h = static_cast<TestHost*>(u);
                h->parallel_calls.fetch_add(1);
                std::atomic<uint32_t> next{0};
                if (grain == 0) grain = 1;
                std::vector<std::thread> workers;
                for (uint32_t w = 0; w < 4; ++w) {
                    workers.emplace_back([&, w] {
                        for (;;) {
                            const uint32_t b = next.fetch_add(grain);
                            if (b >= count) return;
                            fn(fn_user, b, b + grain < count ? b + grain : count, w);
                        }
                    });
                }
                for (auto& t : workers) t.join();
            };
        }
    }
};

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                        \
        }                                                                        \
    } while (0)

#endif
