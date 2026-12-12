// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Survivors do not overlap, priority wins, and blockers keep their ground.
#include "wind_foliage_test.hpp"

int main()
{
    test::section("survivors keep clear of each other", [] {
        test::Fixture fx;
        const auto all = test::grow(fx, {test::foliage_type(fx)}, test::tile(fx));
        for (size_t i = 0; i < all.size(); ++i)
            for (size_t j = i + 1; j < all.size(); ++j) {
                const test::Vec a = fx.host.scene(all[i].position), b = fx.host.scene(all[j].position);
                const double d = sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y));
                CHECK(d > all[i].collision_radius + all[j].collision_radius - 1e-4);
            }
    });
    test::section("a higher priority type takes more ground", [] {
        test::Fixture fx;
        ages_wind_foliage_type low = test::foliage_type(fx), high = low;
        high.overlap_priority = 1.0f;
        high.distribution_seed = 3;
        const auto all = test::grow(fx, {low, high}, test::tile(fx));
        size_t counts[2] = {0, 0};
        for (const auto& i : all) ++counts[i.type];
        CHECK(counts[1] > counts[0]);
    });
    test::section("nothing grows into a blocker", [] {
        test::Fixture fx;
        ages_wind_foliage_instance blocker = {};
        blocker.position = fx.host.point({20, 20, 0});
        blocker.scale = 8.0f;
        blocker.collision_radius = 8.0f;
        const auto all = test::grow(fx, {test::foliage_type(fx)}, test::tile(fx), {blocker});
        CHECK(all.size() > 0);
        for (const auto& i : all) {
            const test::Vec p = fx.host.scene(i.position);
            CHECK(sqrt((p.x - 20) * (p.x - 20) + (p.y - 20) * (p.y - 20)) > 8.0 + i.collision_radius - 1e-4);
        }
    });
    return test::done();
}
