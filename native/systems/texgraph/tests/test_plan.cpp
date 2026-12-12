// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Order, caching, tiles, multi-pass ops, budget and the plan lifecycle.
#include "tg_test.hpp"

int main()
{
    test::section("order and cache", [] {
        test::Fixture fx;
        test::Gpu gpu;
        const ages_tg_instance instance = test::instantiate(fx, test::chain());
        ages_tg_plan_info first = gpu.run(fx, instance);
        CHECK(first.pass_count == 2 && first.output_count == 1);
        ages_tg_plan_info second = gpu.run(fx, instance);
        CHECK(second.pass_count == 0 && second.output_count == 1);
        CHECK(fx.api->cache_invalidate(fx.ctx) == AGES_OK);
        gpu.textures.clear();
        CHECK(gpu.run(fx, instance, 1).pass_count == 2);
    });

    test::section("tiles", [] {
        test::Fixture fx;
        test::Gpu gpu;
        test::Graph g = test::chain();
        g.log2 = 11;
        const ages_tg_instance instance = test::instantiate(fx, g);
        std::vector<ages_tg_pass> passes;
        CHECK(gpu.run(fx, instance, 3, &passes).pass_count == 8);  // 4 tiles of 1024 per node
    });

    test::section("multipass", [] {
        test::Fixture fx;
        test::Gpu gpu;
        test::Graph g;
        const uint32_t c = g.node("constant"), blur = g.node("blur"), distance = g.node("distance");
        g.edge(blur, 0, c);
        g.edge(distance, 0, blur);
        g.output("Out", distance);
        const ages_tg_instance instance = test::instantiate(fx, g);
        // constant 1, blur 2, distance: seed, 4 jump passes at 16 px, resolve.
        CHECK(gpu.run(fx, instance).pass_count == 1 + 2 + 6);
    });

    test::section("lifecycle", [] {
        test::Fixture fx;
        test::Gpu gpu;
        const ages_tg_instance instance = test::instantiate(fx, test::chain());
        ages_tg_plan_info info, other;
        CHECK(gpu.begin(fx, instance, &info) == AGES_OK);
        CHECK(gpu.begin(fx, instance, &other) == AGES_TG_ERR_PLAN_OPEN);
        CHECK(fx.api->plan_commit(fx.ctx, info.serial + 1, 0) == AGES_TG_ERR_NO_PLAN);
        CHECK(fx.api->plan_end(fx.ctx, info.serial, 0) == AGES_ERR_STATE);
        CHECK(fx.api->plan_end(fx.ctx, info.serial, AGES_TG_END_CANCEL) == AGES_OK);
        // Nothing was committed, so everything runs again.
        CHECK(gpu.begin(fx, instance, &other) == AGES_OK && other.pass_count == info.pass_count);
        CHECK(fx.api->plan_end(fx.ctx, other.serial, AGES_TG_END_CANCEL) == AGES_OK);
    });

    test::section("budget", [] {
        test::Fixture fx;
        test::Gpu gpu;
        const ages_tg_instance instance = test::instantiate(fx, test::chain());
        CHECK(fx.api->cache_set_budget(fx.ctx, 64, 10) == AGES_OK);
        ages_tg_plan_info info;
        CHECK(gpu.begin(fx, instance, &info) == AGES_TG_ERR_BUDGET);
        ages_tg_cache_info cache = {};
        cache.size = sizeof(cache);
        cache.version = AGES_TG_CACHE_INFO_VERSION;
        CHECK(fx.api->cache_info(fx.ctx, &cache) == AGES_OK && cache.used_bytes == 0);
    });

    CHECK(test::g_live == 0);
    return test::done();
}
