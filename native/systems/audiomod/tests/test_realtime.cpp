// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The AUDIO calls, analyzer_push and table_render, must not touch the heap or
// the host: every analyzer kind and a table render, counted.
#include <math.h>
#include <stdlib.h>

#include <vector>

#include "tests/am_fixture.hpp"

namespace {
// volatile: the compiler thinks malloc and free cannot see these.
volatile bool g_audio = false;
volatile long g_heap_calls = 0;
#ifndef _WIN32
void count()
{
    if (g_audio) g_heap_calls = g_heap_calls + 1;
}
#endif
}  // namespace

#ifndef _WIN32
// Linked with --wrap, so every call from the library objects lands here.
extern "C" {
void* __real_malloc(size_t);
void* __real_calloc(size_t, size_t);
void* __real_realloc(void*, size_t);
void __real_free(void*);
void* __real_aligned_alloc(size_t, size_t);
void* __wrap_malloc(size_t n)
{
    count();
    return __real_malloc(n);
}
void* __wrap_calloc(size_t n, size_t m)
{
    count();
    return __real_calloc(n, m);
}
void* __wrap_realloc(void* p, size_t n)
{
    count();
    return __real_realloc(p, n);
}
void __wrap_free(void* p)
{
    count();
    __real_free(p);
}
void* __wrap_aligned_alloc(size_t a, size_t n)
{
    count();
    return __real_aligned_alloc(a, n);
}
}
#endif

int main()
{
    Plugin p;
    std::vector<float> noise(2 * 4096);
    for (size_t i = 0; i < noise.size(); ++i) noise[i] = float(sin(double(i) * 0.37) * 0.5);

    for (int32_t kind = AGES_AM_ANALYZER_METER; kind <= AGES_AM_ANALYZER_ONSET; ++kind) {
        ages_am_analyzer_desc desc = {};
        desc.size = sizeof desc;
        desc.version = 1;
        desc.kind = kind;
        desc.mode = kind == AGES_AM_ANALYZER_SPECTRUM ? AGES_AM_SCALE_CONSTANT_Q : AGES_AM_METER_RMS;
        desc.channels = 2;
        desc.sample_rate = 48000;
        ages_am_analyzer analyzer = {};
        CHECK(p.api->analyzer_create(p.ctx, &desc, &analyzer) == AGES_OK);
        const long allocs = p.host.allocs, live = p.host.live;
        g_audio = true;
        for (int block = 0; block < 64; ++block)
            CHECK(p.api->analyzer_push(p.ctx, analyzer, noise.data(), 4096u) == AGES_OK);
        g_audio = false;
        CHECK(p.host.allocs == allocs && p.host.live == live);
    }

    const float samples[4] = {0.0f, 1.0f, 0.0f, -1.0f};
    CHECK(p.api->table_register(p.ctx, 1u, samples, 4u) == AGES_OK);
    std::vector<float> out(1024);
    ages_am_table_state state = {};
    ages_am_table_render render = {};
    render.size = sizeof render;
    render.version = 1;
    render.table_id = 1u;
    render.interpolation = AGES_AM_INTERP_CUBIC;
    render.frames = 1024u;
    render.frequency = 440.0f;
    render.sample_rate = 48000.0f;
    render.amplitude = 1.0f;
    render.out = out.data();
    render.state = &state;
    const long allocs = p.host.allocs;
    g_audio = true;
    CHECK(p.api->table_render(p.ctx, &render) == AGES_OK);
    g_audio = false;
    CHECK(p.host.allocs == allocs);
    CHECK(g_heap_calls == 0);
    return 0;
}
