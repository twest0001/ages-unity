// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A parameter change re-runs only what depends on it; going back is a cache hit.
// Sizes and formats propagate, and equal inputs give equal plans.
#include "tg_test.hpp"

namespace {

test::Graph two_branches()
{
    test::Graph g;
    const uint32_t a = g.node("constant"), ia = g.node("invert");
    const uint32_t b = g.node("constant"), ib = g.node("invert");
    const uint32_t blend = g.node("blend");
    g.param(a, 0, "tint", AGES_TG_TYPE_COLOR, {{0.1f, 0.2f, 0.3f, 1}});
    g.literal(b, 0, AGES_TG_TYPE_COLOR, {{0.9f, 0.8f, 0.7f, 1}});
    g.edge(ia, 0, a);
    g.edge(ib, 0, b);
    g.edge(blend, 0, ia);
    g.edge(blend, 1, ib);
    g.output("Out", blend);
    return g;
}

void set_tint(test::Fixture& fx, ages_tg_instance instance, float r, float g, float b)
{
    ages_tg_param_value v = {};
    v.name_id = ages_name_id("tint");
    v.type = AGES_TG_TYPE_COLOR;
    v.value[0] = r;
    v.value[1] = g;
    v.value[2] = b;
    v.value[3] = 1;
    CHECK(fx.api->instance_set_params(fx.ctx, instance, &v, 1) == AGES_OK);
}

}  // namespace

int main()
{
    test::section("incremental", [] {
        test::Fixture fx;
        test::Gpu gpu;
        const ages_tg_instance instance = test::instantiate(fx, two_branches());
        CHECK(gpu.run(fx, instance).pass_count == 5);
        set_tint(fx, instance, 0.5f, 0.5f, 0.5f);
        CHECK(gpu.run(fx, instance).pass_count == 3);
        set_tint(fx, instance, 0.1f, 0.2f, 0.3f);
        CHECK(gpu.run(fx, instance).pass_count == 0);
    });

    test::section("size and format", [] {
        test::Fixture fx;
        test::Gpu gpu;
        test::Graph g;
        const uint32_t c = g.node("constant"), gray = g.node("grayscale");
        g.nodes[c].size_mode = AGES_TG_SIZE_ABSOLUTE;
        g.nodes[c].size_x = 6;
        g.nodes[c].size_y = 5;
        g.nodes[gray].size_mode = AGES_TG_SIZE_INPUT;
        g.nodes[gray].size_x = -1;
        g.nodes[gray].size_y = -1;
        g.edge(gray, 0, c);
        g.output("Out", gray);
        std::vector<ages_tg_pass> passes;
        CHECK(gpu.run(fx, test::instantiate(fx, g), 1000, &passes).pass_count == 2);
        if (passes.size() == 2) {
            CHECK(passes[0].width == 64 && passes[0].height == 32);
            CHECK(passes[1].width == 32 && passes[1].height == 16);
        }
    });

    test::section("determinism", [] {
        std::vector<ages_tg_pass> passes[2];
        std::vector<uint8_t> data[2];
        for (int run = 0; run < 2; ++run) {
            test::Fixture fx;
            test::Gpu gpu;
            const ages_tg_instance instance = test::instantiate(fx, two_branches());
            ages_tg_plan_info info;
            CHECK(gpu.begin(fx, instance, &info) == AGES_OK);
            passes[run].resize(info.pass_count);
            CHECK(fx.api->plan_passes(fx.ctx, info.serial, 0, info.pass_count, passes[run].data()) == AGES_OK);
            const void* p = nullptr;
            uint64_t size = 0;
            CHECK(fx.api->plan_data(fx.ctx, info.serial, &p, &size) == AGES_OK);
            data[run].assign(static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + size);
            CHECK(fx.api->plan_end(fx.ctx, info.serial, AGES_TG_END_CANCEL) == AGES_OK);
        }
        CHECK(passes[0].size() == passes[1].size() && data[0] == data[1]);
        CHECK(!passes[0].empty() &&
              !memcmp(passes[0].data(), passes[1].data(), passes[0].size() * sizeof(ages_tg_pass)));
    });

    test::section("format", [] {
        test::Fixture fx;
        test::Gpu gpu;
        test::Graph g;
        g.format = AGES_TG_FORMAT_RGBA8;  // 8-bit precision for AUTO nodes
        const uint32_t c = g.node("constant"), gray = g.node("grayscale"), wide = g.node("invert");
        g.nodes[wide].format = AGES_TG_FORMAT_RGBA32F;
        g.edge(gray, 0, c);
        g.edge(wide, 0, gray);
        g.output("Out", wide);
        CHECK(gpu.run(fx, test::instantiate(fx, g)).pass_count == 3);
        ages_tg_cache_info cache = {};
        cache.size = sizeof(cache);
        cache.version = AGES_TG_CACHE_INFO_VERSION;
        CHECK(fx.api->cache_info(fx.ctx, &cache) == AGES_OK && cache.resource_count == 3);
        // 16 x 16: RGBA8 + R8 + RGBA32F
        CHECK(cache.used_bytes == 256u * (4 + 1 + 16));
    });

    test::section("eviction", [] {
        test::Fixture fx;
        test::Gpu gpu;
        test::Graph g = test::chain();
        g.log2 = 6;
        const ages_tg_instance instance = test::instantiate(fx, g);
        const uint64_t budget = 2u * 128u * 128u * 8u;  // two RGBA16F textures at 128 px
        CHECK(fx.api->cache_set_budget(fx.ctx, budget, 10) == AGES_OK);
        CHECK(gpu.run(fx, instance).pass_count == 2);
        CHECK(fx.api->instance_set_size(fx.ctx, instance, 7, 7) == AGES_OK);
        const ages_tg_plan_info info = gpu.run(fx, instance);
        CHECK(info.pass_count == 2 && info.pool_bytes <= budget);
        CHECK(gpu.textures.size() == 2);  // both 64 px textures were destroyed
    });

    CHECK(test::g_live == 0);
    return test::done();
}
