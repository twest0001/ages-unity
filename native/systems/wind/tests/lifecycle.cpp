// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Promotion, grace, fade and the per-species budget.
#include "wind_test.hpp"

int main()
{
    test::section("an instance gets its own track while a force reaches it", [] {
        test::Fixture fx;
        const ages_wind_instance instance = fx.add({0, 0, 0});
        CHECK(fx.run(2).promoted_count == 0);
        const uint32_t shared = fx.offset(instance);
        ages_wind_force_desc d = fx.force(AGES_WIND_FORCE_RADIAL);
        d.origin = fx.host.point({2, 0, 1});
        ages_wind_force f = {};
        REQUIRE_OK(fx.api->force_create(fx.ctx, fx.world, &d, &f));
        const ages_wind_update_info info = fx.step();
        CHECK(info.promoted_count == 1);
        CHECK(info.track_count == AGES_WIND_OCTANTS + 1);
        CHECK(fx.offset(instance) != shared);

        REQUIRE_OK(fx.api->force_destroy(fx.ctx, fx.world, f));
        CHECK(fx.run(120).promoted_count == 1);          // inside the 3 s grace
        CHECK(fx.run(72).fading_count == 1);             // 3.2 s: fading
        CHECK(fx.run(60).promoted_count == 0);           // 4.2 s: back on the shared track
        CHECK(fx.offset(instance) < AGES_WIND_OCTANTS * fx.tree.count());
    });
    test::section("the budget limits tracks and counts what was dropped", [] {
        test::Fixture fx(test::kYUpLeft, 2);
        for (int i = 0; i < 5; ++i) fx.add({0, 0.5 * i, 0});
        ages_wind_force_desc d = fx.force(AGES_WIND_FORCE_RADIAL);
        ages_wind_force f = {};
        REQUIRE_OK(fx.api->force_create(fx.ctx, fx.world, &d, &f));
        const ages_wind_update_info info = fx.step();
        CHECK(info.promoted_count == 2);
        CHECK(info.dropped_promotions == 3);
    });
    test::section("destroying a promoted instance releases its track", [] {
        test::Fixture fx;
        const ages_wind_instance a = fx.add({0, 0, 0});
        const ages_wind_instance b = fx.add({0, 1, 0});
        ages_wind_force_desc d = fx.force(AGES_WIND_FORCE_RADIAL);
        ages_wind_force f = {};
        REQUIRE_OK(fx.api->force_create(fx.ctx, fx.world, &d, &f));
        CHECK(fx.step().promoted_count == 2);
        REQUIRE_OK(fx.api->instances_destroy(fx.ctx, fx.world, &a, 1));
        CHECK(fx.step().promoted_count == 1);
        CHECK(fx.offset(b) != UINT32_MAX);
    });
    return test::done();
}
