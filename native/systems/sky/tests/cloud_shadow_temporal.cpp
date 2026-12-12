// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The cloud shadow temporal kernel reads its new-sample weight and history cut
// angle from the constants: both quality settings must arrive there per light.
// (Editor/NoiseGen/AgesSkyCloudShadowTemporalValidate.cs runs the kernel.)
#include "sky_test.hpp"

int main()
{
    test::section("temporal weight and history cut angle reach the constants", [] {
        test::Fixture fx;
        ages_sky_light light = fx.sun(35, 60);
        light.flags |= AGES_SKY_LIGHT_CAST_CLOUD_SHADOWS;
        CHECK(fx.api->set_lights(fx.ctx, fx.sky, &light, 1) == AGES_OK);
        test::Frame frame;
        const ages_sky_frame_input in = test::frame_input(fx.host, {0, 0, 2}, {1, 0, 0});
        // Past 90 degrees the cosine is negative; it must arrive unchanged.
        const float settings[3][2] = {{1.0f, 0.17453293f}, {0.25f, 0.3f}, {0.0f, 2.0f}};
        for (const auto& setting : settings) {
            ages_sky_quality q = fx.quality();
            q.cloud_shadow_temporal_new_frame_weight = setting[0];
            q.cloud_shadow_temporal_cut_history_rad = setting[1];
            CHECK(fx.api->set_quality(fx.ctx, fx.sky, &q) == AGES_OK);
            CHECK(frame.build(fx, in) == AGES_OK);
            const ages_sky_gpu_clouds& c = frame.constants.clouds;
            CHECK(c.shadow_map_light_dir[0].w == setting[0]);
            CHECK_NEAR(c.shadow_map_light_pos[0].w, cos(setting[1]), 1e-6);
            // A weight below 1 turns the temporal pass on: half resolution trace.
            CHECK(c.shadow_map_tracing_size[0].x == (setting[0] < 1.0f ? 256.0f : 512.0f));
        }
    });
    return test::done();
}
