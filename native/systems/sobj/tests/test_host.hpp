// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the sobj and hsm tests: a leak-counting host, checks, state blob
// helpers and a small PRNG for repeatable random scripts.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <chrono>
#include <vector>

#include "ages/ages_plugin.h"
#include "ages/core/blob.hpp"

namespace test {

inline std::atomic<long> g_live{0};
inline bool g_quiet = false;
inline int g_failures = 0;

#define CHECK(c)                                                                        \
    do {                                                                                \
        if (!(c)) {                                                                     \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c); \
            ++test::g_failures;                                                         \
        }                                                                               \
    } while (0)

// Run one acceptance item and print its verdict.
template <class F>
void section(const char* name, F&& body)
{
    const int before = g_failures;
    body();
    printf("%s %s\n", g_failures == before ? "AGES-PASS" : "AGES-FAIL", name);
    fflush(stdout);
}

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
    if (size > (1ull << 32)) return nullptr;
    unsigned char* raw = static_cast<unsigned char*>(malloc(static_cast<size_t>(size + align + sizeof(void*))));
    if (!raw) return nullptr;
    uintptr_t p = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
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

inline void AGES_CALL log_line(void*, int32_t level, const char* system, const char* msg)
{
    if (!g_quiet && level >= AGES_LOG_ERROR) printf("  [%s] %s\n", system, msg);
}

inline const ages_host_api* host()
{
    static const ages_space space = { sizeof(ages_space), AGES_SPACE_VERSION, { 0, 0, 1 }, { 1, 0, 0 },
                                      { 0, -1, 0 }, AGES_HANDED_RIGHT, 1.0f, 0 };
    static ages_host_api api = {};
    api.size = sizeof(api);
    api.version = AGES_HOST_API_VERSION;
    api.space = &space;
    api.mem_alloc = mem_alloc;
    api.mem_free = mem_free;
    api.log = log_line;
    return &api;
}

typedef std::vector<uint8_t> Bytes;

inline ages_result AGES_CALL write_bytes(void* user, const void* data, uint64_t size)
{
    Bytes* b = static_cast<Bytes*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    b->insert(b->end(), p, p + size);
    return AGES_OK;
}

inline Bytes save_state(const ages_plugin_desc* desc, ages_plugin_ctx* ctx)
{
    Bytes out;
    const ages_writer w = { &out, write_bytes };
    CHECK(desc->state_save(ctx, &w) == AGES_OK);
    return out;
}

// Recompute total_size and CRC after editing a blob.
inline void reseal(Bytes& blob)
{
    if (blob.size() < sizeof(ages_state_header)) return;
    ages_state_header h;
    memcpy(&h, blob.data(), sizeof(h));
    h.total_size = blob.size();
    h.crc32 = ages::crc32(blob.data() + sizeof(h), blob.size() - sizeof(h));
    memcpy(blob.data(), &h, sizeof(h));
}

inline Bytes add_chunk(Bytes blob, uint32_t flags)
{
    ages_state_chunk c = {};
    c.tag = AGES_FOURCC('Z', 'Z', 'Z', 'Z');
    c.version = 9;
    c.flags = flags;
    c.size = 5;
    const uint8_t payload[8] = { 1, 2, 3, 4, 5, 0, 0, 0 };
    const uint8_t* p = reinterpret_cast<const uint8_t*>(&c);
    blob.insert(blob.end(), p, p + sizeof(c));
    blob.insert(blob.end(), payload, payload + 8);
    ages_state_header h;
    memcpy(&h, blob.data(), sizeof(h));
    h.chunk_count += 1;
    memcpy(blob.data(), &h, sizeof(h));
    reseal(blob);
    return blob;
}

// splitmix64: scripts must not depend on the library's own PRNG.
struct Random {
    uint64_t s;
    explicit Random(uint64_t seed) : s(seed) {}
    uint64_t u64()
    {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    uint32_t below(uint32_t n) { return n ? static_cast<uint32_t>(u64() % n) : 0; }
    float range(float a, float b) { return a + (b - a) * (static_cast<float>(u64() >> 40) / 16777216.0f); }
};

// A damaged copy of a blob: bytes flipped, words overwritten or the tail cut.
inline Bytes mutate(const Bytes& in, Random& rng)
{
    Bytes b = in;
    const uint32_t kind = rng.below(8);
    if (kind == 0 && !b.empty()) b.resize(rng.below(static_cast<uint32_t>(b.size())));
    else if (kind == 1) b.resize(b.size() + 1 + rng.below(64), static_cast<uint8_t>(rng.u64()));
    const uint32_t edits = 1 + rng.below(6);
    for (uint32_t i = 0; i < edits && b.size() >= 4; ++i) {
        const uint32_t at = rng.below(static_cast<uint32_t>(b.size() - 3));
        if (rng.below(2)) {
            b[at] = static_cast<uint8_t>(b[at] ^ (1u << rng.below(8)));
        } else {
            static const uint32_t words[] = { 0, 1, 2, 7, 8, 64, 255, 65535, 0x7FFFFFFF, 0x80000000u, 0xFFFFFFFEu, 0xFFFFFFFFu };
            const uint32_t w = rng.below(2) ? words[rng.below(12)] : static_cast<uint32_t>(rng.u64());
            memcpy(&b[at & ~3u], &w, 4);
        }
    }
    return b;
}

inline double now_ms()
{
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

// Timing limits only bind in optimised builds without sanitizers.
inline bool timing_enforced()
{
#if !defined(__OPTIMIZE__) || defined(__SANITIZE_ADDRESS__)
    return false;
#else
    return true;
#endif
}

} // namespace test
