// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// render_range must not allocate, free, log or call the host: ten seconds of audio
// with commands, finishing, reset and a live update, counted.
#include <stdlib.h>
#include <string.h>

#include "tests/control_graph.hpp"
#include "tests/fx_graph.hpp"
#include "tests/m1_graphs.hpp"

using namespace ages::ag;
using namespace ages::ag::test;

namespace {
// volatile: the compiler thinks malloc and free cannot see these.
volatile bool g_rendering = false;
volatile long g_heap_calls = 0, g_host_calls = 0;
void count(volatile long& calls)
{
    if (g_rendering) calls = calls + 1;
}
} // namespace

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
    count(g_heap_calls);
    return __real_malloc(n);
}
void* __wrap_calloc(size_t n, size_t m)
{
    count(g_heap_calls);
    return __real_calloc(n, m);
}
void* __wrap_realloc(void* p, size_t n)
{
    count(g_heap_calls);
    return __real_realloc(p, n);
}
void __wrap_free(void* p)
{
    count(g_heap_calls);
    __real_free(p);
}
void* __wrap_aligned_alloc(size_t a, size_t n)
{
    count(g_heap_calls);
    return __real_aligned_alloc(a, n);
}
}
#endif

namespace {

void* AGES_CALL counted_alloc(void* user, uint64_t size, uint64_t align, uint32_t tag)
{
    count(g_host_calls);
    return TestHost::alloc_fn(user, size, align, tag);
}
void AGES_CALL counted_free(void* user, void* ptr)
{
    count(g_host_calls);
    TestHost::free_fn(user, ptr);
}
void AGES_CALL counted_log(void*, int32_t, const char*, const char*) { count(g_host_calls); }
void AGES_CALL counted_begin(void*, const char*) { count(g_host_calls); }
void AGES_CALL counted_end(void*) { count(g_host_calls); }

constexpr uint32_t kNoInput = 0xFFFFFFFFu;

void run(const std::vector<uint8_t>& graph, const std::vector<uint8_t>& changed, uint32_t trigger_input,
         uint32_t float_input)
{
    const Click click;
    Plugin p;
    p.host.api.mem_alloc = counted_alloc;
    p.host.api.mem_free = counted_free;
    p.host.api.log = counted_log;
    p.host.api.profile_begin = counted_begin;
    p.host.api.profile_end = counted_end;
    register_click(p, click);
    CHECK(p.register_graph(1, graph) == AGES_OK);
    const ages_ag_instance i = p.create(1, 0, AGES_AG_INSTANCE_PLAY);

    std::vector<float> out(2 * 1024);
    ages_ag_event events[64];
    const uint32_t sizes[] = {1, 7, 256, 480, 1000, 1024};
    uint32_t round = 0;
    for (uint64_t frames = 0; frames < 480000; ++round) {
        ages_ag_command c = command(i, AGES_AG_CMD_TRIGGER, trigger_input, frames + 100);
        CHECK(p.api->instance_post(p.ctx, &c, 1) == AGES_OK);
        if (float_input != kNoInput) {
            c = command(i, AGES_AG_CMD_SET, float_input, frames, float_bits(200.0f + (float)(round % 50) * 100.0f),
                        AGES_AG_TYPE_FLOAT);
            CHECK(p.api->instance_post(p.ctx, &c, 1) == AGES_OK);
        }
        if (round % 97 == 50) {
            c = command(i, AGES_AG_CMD_RESET, 0, frames);
            CHECK(p.api->instance_post(p.ctx, &c, 1) == AGES_OK);
        }
        if (round % 101 == 60)
            CHECK(p.register_graph(1, round % 202 == 60 ? changed : graph, AGES_AG_REGISTER_LIVE_UPDATE) == AGES_OK);
        const uint32_t n = sizes[round % 6];
        g_rendering = true;
        const ages_ag_render_item item =
            p.render(i, out.data(), n, 2, events, 64, AGES_AG_RENDER_VALUES | AGES_AG_RENDER_METER);
        g_rendering = false;
        CHECK(item.status >= 0);
        frames += n;
        CHECK(p.api->collect(p.ctx, nullptr) == AGES_OK);
    }
    CHECK(g_heap_calls == 0);
    CHECK(g_host_calls == 0);
}

} // namespace

int main()
{
#ifndef _WIN32
    // The counters work.
    g_rendering = true;
    void* volatile block = malloc(32); // the pair must not be optimised away
    free(block);
    g_rendering = false;
    CHECK(g_heap_calls == 2);
    g_heap_calls = 0;
#endif
    run(control_graph(1.5f), control_graph(2.0f), kGo, kLevel);
    run(fx_graph(), fx_graph(800.0f, false), kFxReset, kFxCutoff);
    run(synth_pad_graph(), synth_pad_graph(), 0, 1);
    run(footsteps_graph(), footsteps_graph(), 0, kNoInput);
    run(drone_graph(), drone_graph(), 0, 1);
    return 0;
}
