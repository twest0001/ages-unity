// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Previous-frame mapping across add and destroy, camera cut, power ratio.
#include "ml_test.hpp"

using namespace test;

int main()
{
    section("manylight.prev_index.mapping", [] {
        Fixture fx;
        const ages_manylight_light a = fx.add({5, 0, 0});
        fx.add({6, 0, 0});
        fx.add({7, 0, 0});
        const ages_manylight_frame_input in = frame_input(fx.host);
        Frame f;
        CHECK(f.build(fx, in) == AGES_OK);
        CHECK(f.out.history_valid == 0 && f.out.state_frame_index == 0);
        CHECK(f.out.dirty == (AGES_MANYLIGHT_DIRTY_RESOURCES | AGES_MANYLIGHT_DIRTY_HISTORY));
        for (int i = 0; i < 3; ++i) CHECK(f.prev[i] == AGES_MANYLIGHT_NO_INDEX && f.ratio[i] == 1.0f);

        CHECK(f.build(fx, in) == AGES_OK);
        CHECK(f.out.history_valid == 1 && f.out.dirty == 0 && f.out.state_frame_index == 1);
        CHECK(f.constants.counts[2] & AGES_MANYLIGHT_FRAME_HISTORY_VALID);
        for (uint32_t i = 0; i < 3; ++i) CHECK(f.prev[i] == i);

        CHECK(fx.api->light_destroy(fx.ctx, fx.scene, a) == AGES_OK);
        CHECK(f.build(fx, in) == AGES_OK);
        CHECK(f.out.light_count == 2 && f.prev[0] == 1 && f.prev[1] == 2);

        fx.add({8, 0, 0}); // takes the freed slot, with a new generation
        CHECK(f.build(fx, in) == AGES_OK);
        CHECK(f.out.light_count == 3);
        CHECK(f.prev[0] == AGES_MANYLIGHT_NO_INDEX && f.prev[1] == 0 && f.prev[2] == 1);
    });
    section("manylight.prev_index.camera_cut", [] {
        Fixture fx;
        fx.add({5, 0, 0});
        ages_manylight_frame_input in = frame_input(fx.host);
        Frame f;
        CHECK(f.build(fx, in) == AGES_OK);
        in.flags |= AGES_MANYLIGHT_FRAME_CAMERA_CUT;
        CHECK(f.build(fx, in) == AGES_OK);
        CHECK(f.out.history_valid == 0 && f.prev[0] == AGES_MANYLIGHT_NO_INDEX);
        CHECK(f.out.dirty == AGES_MANYLIGHT_DIRTY_HISTORY);
    });
    section("manylight.power_ratio", [] {
        CHECK_NEAR(ages_manylight_epic_power_history_ratio(8.0f, 4.0f, 1.0f), 2.0, 1e-6);
        CHECK_NEAR(ages_manylight_epic_power_history_ratio(1.0f, 0.0f, 1.0f), 100.0, 1e-3);
        Fixture fx;
        const ages_manylight_light a = fx.add({5, 0, 0});
        ages_manylight_frame_input in = frame_input(fx.host);
        Frame f;
        CHECK(f.build(fx, in) == AGES_OK);
        ages_manylight_light_desc d = fx.light_desc();
        d.position = fx.host.point({5, 0, 0});
        d.range = fx.host.units(10.0);
        d.intensity = 50.0f;
        CHECK(fx.api->lights_update(fx.ctx, fx.scene, &a, &d, 1) == AGES_OK);
        CHECK(f.build(fx, in) == AGES_OK);
        CHECK_NEAR(f.ratio[0], 2.0, 1e-5);
        in.pre_exposure = 2.0f; // same light, twice the exposure: no change in power
        CHECK(f.build(fx, in) == AGES_OK);
        CHECK_NEAR(f.ratio[0], 1.0, 1e-5);
        CHECK_NEAR(f.constants.sampling[3], 2.0, 0.0);
        CHECK_NEAR(f.constants.shading[2], 1.0, 0.0);
    });
    return done();
}
