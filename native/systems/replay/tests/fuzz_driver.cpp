// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// fuzz_driver.cpp - a deterministic mutation driver for builds without libFuzzer (AGES own
// code, MIT). Links with one fuzz_<name>.cpp and runs it over tests/corpus/<name>/ and
// mutations of those seeds.   usage: <exe> [-runs=N] [-seed=S] [corpus dir]
#include <dirent.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef AGES_FUZZ_NAME
#define AGES_FUZZ_NAME "container"
#endif

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);

namespace {

constexpr size_t kMaxInput = 1u << 18;
constexpr int kMaxSeeds = 256;

struct Seed { char name[256]; uint8_t* data; size_t size; };
Seed g_seeds[kMaxSeeds];
int g_count = 0;

uint64_t g_rng = 1;
uint32_t rnd() {
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 7;
    g_rng ^= g_rng << 17;
    return (uint32_t)(g_rng >> 16);
}
size_t below(size_t n) { return n ? rnd() % n : 0; }

int by_name(const void* a, const void* b) {
    return strcmp(static_cast<const Seed*>(a)->name, static_cast<const Seed*>(b)->name);
}

void load(const char* dir) {
    DIR* d = opendir(dir);
    if (!d) return;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.' || g_count == kMaxSeeds) continue;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        FILE* f = fopen(path, "rb");
        if (!f) continue;
        Seed& s = g_seeds[g_count];
        s.data = static_cast<uint8_t*>(malloc(kMaxInput));
        s.size = s.data ? fread(s.data, 1, kMaxInput, f) : 0;
        fclose(f);
        snprintf(s.name, sizeof s.name, "%s", e->d_name);
        if (s.data) ++g_count;
    }
    closedir(d);
    qsort(g_seeds, (size_t)g_count, sizeof(Seed), by_name); // same order on every system
}

// One mutation in place; returns the new size.
size_t mutate(uint8_t* b, size_t n) {
    if (!n) return n;
    static const uint64_t edges[] = {0, 1, 7, 8, 40, 255, 256, 65535, 65536, 1u << 20, 64u << 20,
                                     (64u << 20) + 1, 1u << 22, 0x7fffffffu, 0xffffffffu, ~0ull};
    switch (below(8)) {
    case 0: b[below(n)] ^= (uint8_t)(1u << below(8)); break;
    case 1: b[below(n)] = (uint8_t)rnd(); break;
    case 2: return below(4) ? n - below(n < 64 ? n : 64) : below(n);        // truncate
    case 3: case 4: {                                                       // size field to an edge
        const size_t w = below(3) == 0 ? 8 : 4;
        if (n < w) break;
        const uint64_t v = below(4) == 0 ? (uint64_t)n + below(3) - 1 : edges[below(sizeof edges / sizeof *edges)];
        memcpy(b + (below(n - w + 1) & ~(size_t)3), &v, w);
        break;
    }
    case 5: {                                                               // splice from another seed
        const Seed& s = g_seeds[below((size_t)g_count)];
        const size_t len = 8 + (below(512) & ~(size_t)7);
        if (len > n || len > s.size) break;
        memcpy(b + (below(n - len + 1) & ~(size_t)7), s.data + (below(s.size - len + 1) & ~(size_t)7), len);
        break;
    }
    case 6: {                                                               // duplicate a range
        const size_t len = 8 + (below(256) & ~(size_t)7);
        if (len > n || n + len > kMaxInput) break;
        const size_t at = below(n - len + 1) & ~(size_t)7;
        memmove(b + at + len, b + at, n - at);
        return n + len;
    }
    default: {                                                              // small arithmetic
        if (n < 4) break;
        const size_t at = below(n - 3) & ~(size_t)3;
        uint32_t v;
        memcpy(&v, b + at, 4);
        v += (uint32_t)below(33) - 16;
        memcpy(b + at, &v, 4);
        break;
    }
    }
    return n;
}

} // namespace

int main(int argc, char** argv) {
    long runs = 20000;
    const char* dir = "corpus/" AGES_FUZZ_NAME;
    for (int i = 1; i < argc; ++i) {
        if (strncmp(argv[i], "-runs=", 6) == 0) runs = strtol(argv[i] + 6, nullptr, 10);
        else if (strncmp(argv[i], "-seed=", 6) == 0) g_rng = strtoull(argv[i] + 6, nullptr, 10) | 1;
        else dir = argv[i];
    }
    load(dir);
    if (!g_count) {
        printf("AGES-FAIL test_fuzz_%s_smoke: no seeds in %s\n", AGES_FUZZ_NAME, dir);
        return 1;
    }
    for (int i = 0; i < g_count; ++i) LLVMFuzzerTestOneInput(g_seeds[i].data, g_seeds[i].size);
    uint8_t* work = static_cast<uint8_t*>(malloc(kMaxInput));
    if (!work) return 1;
    for (long r = 0; r < runs; ++r) {
        const Seed& s = g_seeds[below((size_t)g_count)];
        size_t n = s.size;
        memcpy(work, s.data, n);
        for (size_t m = 1 + below(4); m; --m) n = mutate(work, n);
        // exact-size allocation, so over-reads are caught
        uint8_t* in = static_cast<uint8_t*>(malloc(n ? n : 1));
        if (!in) return 1;
        memcpy(in, work, n);
        LLVMFuzzerTestOneInput(in, n);
        free(in);
    }
    free(work);
    for (int i = 0; i < g_count; ++i) free(g_seeds[i].data);
    printf("AGES-PASS test_fuzz_%s_smoke (%d seeds, %ld mutations)\n", AGES_FUZZ_NAME, g_count, runs);
    return 0;
}
