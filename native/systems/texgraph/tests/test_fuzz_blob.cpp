// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Mutated graph blobs, with the content hash repaired so validation gets past it.
// Anything accepted must also plan without breaking the executor's rules.
#include "tg_test.hpp"

int main()
{
    test::section("fuzz blob", [] {
        test::Graph g = test::chain();
        const std::vector<uint8_t> good = g.build();
        uint64_t seed = 0x9E3779B97F4A7C15ull;
        for (int round = 0; round < 20000; ++round) {
            std::vector<uint8_t> bad = good;
            for (int k = 0; k < 1 + round % 4; ++k) {
                seed ^= seed << 13;
                seed ^= seed >> 7;
                seed ^= seed << 17;
                const size_t at = sizeof(ages_tg_graph_header) + size_t(seed % (bad.size() - sizeof(ages_tg_graph_header)));
                bad[at] = uint8_t(seed >> 32);
            }
            const uint64_t h = test::Graph::hash(bad.data() + 72, bad.size() - 72);
            memcpy(bad.data() + 16, &h, 8);
            test::Fixture fx;
            if (fx.api->graph_register(fx.ctx, 1, test::view(bad)) != AGES_OK) continue;
            ages_tg_instance_desc d = {};
            d.size = sizeof(d);
            d.version = AGES_TG_INSTANCE_DESC_VERSION;
            d.graph_id = 1;
            ages_tg_instance instance = {};
            if (fx.api->instance_create(fx.ctx, &d, &instance) != AGES_OK) continue;
            test::Gpu gpu;
            ages_tg_plan_info info;
            if (gpu.begin(fx, instance, &info) == AGES_OK)
                CHECK(fx.api->plan_end(fx.ctx, info.serial, AGES_TG_END_CANCEL) == AGES_OK);
        }
    });
    CHECK(test::g_live == 0);
    return test::done();
}
