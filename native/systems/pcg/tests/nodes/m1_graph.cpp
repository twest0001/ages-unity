// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// pcg.m1_graph: heightfield -> surface sampler -> spatial noise -> density filter
// -> self pruning -> mesh spawner, run through the public table with
// exec_run_blocking. The batches are the same in ten fresh contexts and match the
// checked-in golden hashes (AGES_UPDATE_GOLDEN=1 rewrites them).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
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
    const auto add = [&](int32_t kind, const void* settings, uint32_t size) {
        const ages::pcg::NodeKind* k = registry.find(kind);
        CHECK(k);
        const uint32_t n = g.node(uint32_t(kind), settings ? settings : k->default_settings,
                                  settings ? size : k->settings_size);
        g.pins(n, k->pins, k->pin_count);
        return n;
    };
    const uint32_t input = add(AGES_PCG_NODE_INPUT, nullptr, 0);
    const uint32_t output = add(AGES_PCG_NODE_OUTPUT, nullptr, 0);
    g.set_io(input, output);

    const ages_pcg_get_sources_settings sources = {AGES_PCG_DATA_SURFACE, AGES_PCG_TAGS_ALL, 1,
                                                   {ages_name_id("terrain")}, AGES_PCG_GETSRC_PER_SOURCE};
    const uint32_t terrain = add(AGES_PCG_NODE_GET_SOURCES, &sources, sizeof sources);
    const ages_pcg_surface_sampler_settings sample = {{0.5, 0.5, 0.5}, 0.2f, 1.0f, 0, 1, 1.0f, 0, 0, 0};
    const uint32_t sampler = add(AGES_PCG_NODE_SURFACE_SAMPLER, &sample, sizeof sample);
    const uint32_t noise = add(AGES_PCG_NODE_SPATIAL_NOISE, nullptr, 0);
    const uint32_t filter = add(AGES_PCG_NODE_DENSITY_FILTER, nullptr, 0);
    const uint32_t prune = add(AGES_PCG_NODE_SELF_PRUNING, nullptr, 0);
    ages_pcg_spawn_entry entries[2] = {};
    entries[0] = {101, 3, 0, {{-0.5, -0.5, 0}, {0.5, 0.5, 3}}};
    entries[1] = {102, 1, 0, {{-1, -1, 0}, {1, 1, 1}}};
    ages_pcg_spawner_settings spawn = {};
    spawn.entries_offset = g.data(entries, sizeof entries);
    spawn.entry_count = 2;
    spawn.apply_bounds_to_points = 1;
    spawn.merge_inputs = 1;
    const uint32_t spawner = add(AGES_PCG_NODE_MESH_SPAWNER, &spawn, sizeof spawn);

    g.edge(terrain, "Out", sampler, "Surface");
    g.edge(sampler, "Out", noise, "In");
    g.edge(noise, "Out", filter, "In");
    g.edge(filter, "Out", prune, "In");
    g.edge(prune, "Out", spawner, "In");
    return g.build();
}

// One line per batch, sorted: what the scene holds after a full generation.
std::string generate(const std::vector<uint8_t>& blob, bool reverse)
{
    Host host;
    host.reverse = reverse;
    std::string out;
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

        std::vector<float> heights(129 * 129);
        for (int j = 0; j < 129; ++j)
            for (int i = 0; i < 129; ++i)
                heights[size_t(j) * 129 + i] = float(0.001 * (i - 64) * (i - 64) + 0.0005 * (j - 32) * (j - 32));
        ages_pcg_heightfield_desc hf = {};
        hf.size = sizeof hf;
        hf.version = AGES_PCG_HEIGHTFIELD_DESC_VERSION;
        hf.samples_x = hf.samples_y = 129;
        hf.spacing_x = hf.spacing_y = 1.0;
        hf.height_scale = 1.0;
        hf.heights = ages_cview{heights.data(), heights.size(), sizeof(float), 0};
        ages_pcg_source_desc sd = {};
        sd.size = sizeof sd;
        sd.version = AGES_PCG_SOURCE_DESC_VERSION;
        sd.source_id = 5;
        sd.revision = 1;
        sd.kind = AGES_PCG_SOURCE_HEIGHTFIELD;
        sd.tag_count = 1;
        sd.tags[0] = ages_name_id("terrain");
        sd.transform.rot = ages_pcg_dquat{0, 0, 0, 1};
        sd.transform.scale = ages_pcg_dvec3{1, 1, 1};
        sd.kind_desc = &hf;
        CHECK(api->source_set(ctx, world, &sd) == AGES_OK);

        ages_pcg_generator_desc gd = {};
        gd.size = sizeof gd;
        gd.version = AGES_PCG_GENERATOR_DESC_VERSION;
        gd.graph_asset_id = 1;
        gd.user = 9;
        gd.transform.rot = ages_pcg_dquat{0, 0, 0, 1};
        gd.transform.pos = ages_pcg_dvec3{64, 64, 0};
        gd.transform.scale = ages_pcg_dvec3{1, 1, 1};
        gd.half_extents = ages_pcg_dvec3{60, 60, 40};
        gd.seed = 424242;
        gd.flags = AGES_PCG_GEN_PARTITIONED;
        gd.default_grid_m = 64;
        ages_pcg_generator generator = {};
        CHECK(api->generator_create(ctx, world, &gd, &generator) == AGES_OK);
        CHECK(api->generator_request(ctx, generator, AGES_PCG_REQUEST_GENERATE, nullptr) == AGES_OK);
        int32_t status = -1;
        CHECK(api->exec_run_blocking(ctx, world, 60ull * 1000000000ull, &status) == AGES_OK);
        CHECK(status == AGES_PCG_STATUS_IDLE);

        std::vector<std::string> lines;
        ages_pcg_event events[16];
        uint32_t n = 0;
        do {
            CHECK(api->events_drain(ctx, world, events, 16, &n) == AGES_OK);
            for (uint32_t i = 0; i < n; ++i) {
                const ages_pcg_event& e = events[i];
                CHECK(e.kind != AGES_PCG_EVENT_NODE_ERROR);
                if (e.kind != AGES_PCG_EVENT_BATCH_ADDED) continue;
                ages_pcg_batch_info b = {};
                b.size = sizeof b;
                CHECK(api->batch_info(ctx, world, e.batch_id, &b) == AGES_OK);
                char text[200];
                snprintf(text, sizeof text, "cell %d,%d,%d entry %u asset %llu count %u hash %016llx\n", b.cell.x,
                         b.cell.y, b.cell.z, b.entry_index, static_cast<unsigned long long>(b.asset_id),
                         b.instance_count, static_cast<unsigned long long>(b.content_hash));
                lines.push_back(text);
            }
        } while (n);
        std::sort(lines.begin(), lines.end());
        for (const std::string& l : lines) out += l;
        desc->shutdown(ctx);
    }
    CHECK(host.errors == 0);
    CHECK(host.live == 0);
    return out;
}

void golden(const std::string& text)
{
    const std::string path = std::string(AGES_TEST_DATA_DIR) + "/nodes/golden/m1_graph.txt";
    if (getenv("AGES_UPDATE_GOLDEN")) {
        FILE* f = fopen(path.c_str(), "wb");
        CHECK(f && fwrite(text.data(), 1, text.size(), f) == text.size());
        fclose(f);
        return;
    }
    FILE* f = fopen(path.c_str(), "rb");
    CHECK(f);
    std::string want;
    char buffer[4096];
    for (size_t n; (n = fread(buffer, 1, sizeof buffer, f)) > 0;) want.append(buffer, n);
    fclose(f);
    if (want != text) fprintf(stderr, "want:\n%sgot:\n%s", want.c_str(), text.c_str());
    CHECK(want == text);
}

}  // namespace

int main()
{
    const std::vector<uint8_t> blob = graph();
    const std::string first = generate(blob, false);
    CHECK(!first.empty());
    for (int run = 1; run < 10; ++run) CHECK(generate(blob, run % 2 != 0) == first);
    golden(first);
    printf("AGES-PASS pcg.m1_graph\n");
    return 0;
}
