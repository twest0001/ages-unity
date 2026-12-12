// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Presets equal the ported defaults; set_quality clamps; block size and version.
#include "ml_test.hpp"

using namespace test;

int main()
{
    {
        Fixture fx;
        ages_manylight_quality q = {};
        q.size = sizeof(q);
        q.version = 1;
        section("manylight.defaults.preset", [&] {
            CHECK(fx.api->quality_preset(fx.ctx, AGES_MANYLIGHT_PRESET_DEFAULT, &q) == AGES_OK);
            ages_manylight_quality ref = q;
            ages_manylight_epic_quality_defaults(&ref);
            CHECK(memcmp(&ref, &q, sizeof(q)) == 0);
            CHECK(q.downsample_mode == 2 && q.samples_per_pixel == 4);
            CHECK(q.max_lights_per_cell == 32 && q.grid_pixel_size == 64 && q.grid_slices == 32);
            CHECK(q.temporal_max_frames == 12 && q.temporal_min_frames_history_miss == 4);
            CHECK(fx.api->quality_preset(fx.ctx, 3, &q) == AGES_ERR_INVALID_ARG);
            ages_manylight_quality wrong = q;
            wrong.version = 2;
            CHECK(fx.api->quality_preset(fx.ctx, 0, &wrong) == AGES_ERR_VERSION);
        });
        section("manylight.defaults.clamp", [&] {
            ages_manylight_quality in = q;
            in.samples_per_pixel = 3;
            in.downsample_mode = 9;
            in.max_lights_per_cell = 10000;
            in.grid_pixel_size = 0;
            in.min_sample_weight = NAN;
            in.features = 0xFFFFFFFFu;
            CHECK(fx.api->set_quality(fx.ctx, fx.scene, &in) == AGES_OK);
            ages_manylight_quality out = {};
            out.size = sizeof(out);
            out.version = 1;
            CHECK(fx.api->get_quality(fx.ctx, fx.scene, &out) == AGES_OK);
            CHECK(out.samples_per_pixel == 2 && out.downsample_mode == 2);
            CHECK(out.max_lights_per_cell == AGES_MANYLIGHT_MAX_LIGHTS_PER_CELL && out.grid_pixel_size == 8);
            CHECK_NEAR(out.min_sample_weight, 0.001, 1e-9);
            CHECK(out.features == 0x3Fu);
        });
    }
    return done();
}
