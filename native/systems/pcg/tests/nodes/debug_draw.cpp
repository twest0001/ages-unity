// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.debug_draw: the editor's small graph (points grid -> spatial noise with
// AGES_PCG_NODEF_DEBUG -> mesh spawner) through the public table with the ported
// nodes. A partitioned generation must report AGES_PCG_BATCH_DEBUG batches that
// hold one box per noise output point, beside the spawner's instances.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_pcg.h"
#include "graph_builder.hpp"
#include "test_support.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

struct Host : TestHost {
    bool reverse = false;  // run parallel_for ranges back to front
    uint64_t clock = 0;
    long errors = 0;

    Host()
    {
        space.right = ages_vec3{1, 0, 0};
        space.forward = ages_vec3{0, 1, 0};
        space.up = ages_vec3{0, 0, 1};
        space.handedness = AGES_HANDED_RIGHT;
        space.meters_per_unit = 1.0f;
        api.mem_alloc = allocate;
        api.mem_free = release;
        api.log = log_line;
        api.time_ns = now;
        api.parallel_for = parallel_for;
        api.worker_count = worker_count;
    }
    static Host* of(void* user) { return static_cast<Host*>(static_cast<TestHost*>(user)); }
    static void* AGES_CALL allocate(void* user, uint64_t size, uint64_t align, uint32_t)
    {
        if (align < sizeof(void*)) align = sizeof(void*);
        void* raw = malloc(size_t(size + align + sizeof(void*)));
        if (!raw) return nullptr;
        const uintptr_t at = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
        reinterpret_cast<void**>(at)[-1] = raw;
        ++of(user)->live;
        return reinterpret_cast<void*>(at);
    }
    static void AGES_CALL release(void* user, void* ptr)
    {
        if (!ptr) return;
        --of(user)->live;
        free(static_cast<void**>(ptr)[-1]);
    }
    static void AGES_CALL log_line(void* user, int32_t level, const char* system, const char* message)
    {
        if (level >= AGES_LOG_ERROR) ++of(user)->errors;
        if (level >= AGES_LOG_WARN) fprintf(stderr, "[%s] %s\n", system, message);
    }
    static uint64_t AGES_CALL now(void* user) { return of(user)->clock += 1000; }
    static void AGES_CALL parallel_for(void* user, uint32_t count, uint32_t, ages_range_fn fn, void* fn_user)
    {
        const bool reverse = of(user)->reverse;
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t at = reverse ? count - 1 - i : i;
            fn(fn_user, at, at + 1, 0);
        }
    }
    static uint32_t AGES_CALL worker_count(void*) { return 1; }
};

std::vector<uint8_t> graph()
{
    ages::pcg::NodeRegistry registry;
    ages::pcg::register_nodes(registry);
    GraphBuilder g(false);
    const auto add = [&](int32_t kind, uint32_t flags) {
        const ages::pcg::NodeKind* k = registry.find(kind);
        CHECK(k);
        const uint32_t n = g.node(uint32_t(kind), k->default_settings, k->settings_size, flags);
        g.pins(n, k->pins, k->pin_count);
        return n;
    };
    const uint32_t input = add(AGES_PCG_NODE_INPUT, 0);
    const uint32_t output = add(AGES_PCG_NODE_OUTPUT, 0);
    g.set_io(input, output);
    const uint32_t grid = add(AGES_PCG_NODE_CREATE_POINTS_GRID, 0);
    const uint32_t noise = add(AGES_PCG_NODE_SPATIAL_NOISE, AGES_PCG_NODEF_DEBUG);
    const uint32_t spawner = add(AGES_PCG_NODE_MESH_SPAWNER, 0);
    g.edge(grid, "Out", noise, "In");
    g.edge(noise, "Out", spawner, "In");
    g.edge(spawner, "Out", output, "In");
    return g.build();
}

void run(const std::vector<uint8_t>& blob, uint32_t gen_flags)
{
    Host host;
    {
        const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
        ages_plugin_ctx* ctx = nullptr;
        CHECK(desc && desc->init(&host.api, &ctx) == AGES_OK);
        const ages_pcg_api* api = static_cast<const ages_pcg_api*>(desc->api);
        ages_pcg_asset_info info = {};
        info.size = sizeof info;
        CHECK(api->asset_register(ctx, 1, ages_cview{blob.data(), blob.size(), 1, 0}, &info) == AGES_OK);
        ages_pcg_world_desc wd = {};
        wd.size = sizeof wd;
        wd.version = AGES_PCG_WORLD_DESC_VERSION;
        ages_pcg_world world = {};
        CHECK(api->world_create(ctx, &wd, &world) == AGES_OK);
        ages_pcg_generator_desc gd = {};
        gd.size = sizeof gd;
        gd.version = AGES_PCG_GENERATOR_DESC_VERSION;
        gd.graph_asset_id = 1;
        gd.transform.rot = ages_pcg_dquat{0, 0, 0, 1};
        gd.transform.scale = ages_pcg_dvec3{1, 1, 1};
        gd.half_extents = ages_pcg_dvec3{20, 20, 5};
        gd.seed = 42;
        gd.flags = gen_flags;
        ages_pcg_generator generator = {};
        CHECK(api->generator_create(ctx, world, &gd, &generator) == AGES_OK);
        CHECK(api->generator_request(ctx, generator, AGES_PCG_REQUEST_GENERATE, nullptr) == AGES_OK);
        int32_t status = -1;
        CHECK(api->exec_run_blocking(ctx, world, 60ull * 1000000000ull, &status) == AGES_OK);
        CHECK(status == AGES_PCG_STATUS_IDLE);
        uint64_t debug = 0, instances = 0;
        ages_pcg_event events[16];
        uint32_t n = 0;
        do {
            CHECK(api->events_drain(ctx, world, events, 16, &n) == AGES_OK);
            for (uint32_t i = 0; i < n; ++i) {
                CHECK(events[i].kind != AGES_PCG_EVENT_NODE_ERROR);
                if (events[i].kind != AGES_PCG_EVENT_BATCH_ADDED) continue;
                ages_pcg_batch_info b = {};
                b.size = sizeof b;
                CHECK(api->batch_info(ctx, world, events[i].batch_id, &b) == AGES_OK);
                if (b.kind == AGES_PCG_BATCH_DEBUG) debug += b.instance_count;
                if (b.kind == AGES_PCG_BATCH_INSTANCES) instances += b.instance_count;
            }
        } while (n);
        fprintf(stderr, "flags %u: %llu debug boxes, %llu instances\n", gen_flags,
                static_cast<unsigned long long>(debug), static_cast<unsigned long long>(instances));
        CHECK(debug > 0);
        desc->shutdown(ctx);
    }
    CHECK(host.errors == 0);
    CHECK(host.live == 0);
}

}  // namespace

int main()
{
    const std::vector<uint8_t> blob = graph();
    run(blob, 0);
    run(blob, AGES_PCG_GEN_PARTITIONED);
    printf("AGES-PASS pcg.debug_draw\n");
    return 0;
}
