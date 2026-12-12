// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The froxel slice distribution, slice = log2(z * B + O) * S: slice 0 sits
// 9.5 cm past the near distance, the last slice ends at the fog distance.
#include "sky_test.hpp"

namespace {

double slice(const ages_sky_f4& p, double z) { return log2(z * p.x + p.y) * p.z; }

} // namespace

int main()
{
    test::section("slice distribution endpoints in every space", [] {
        const test::SpaceKind kinds[3] = {test::kZUpCm, test::kYUpLeft, test::kYUpRight};
        for (test::SpaceKind kind : kinds) {
            test::Fixture fx(kind);
            const double mpu = fx.host.space.meters_per_unit;
            const float starts[3] = {0.0f, 0.05f, 5.0f};
            for (float start : starts) {
                ages_sky_height_fog f = fx.fog();
                f.flags |= AGES_SKY_FOG_VOLUMETRIC;
                f.volumetric_start_distance_m = start;
                CHECK(fx.api->set_height_fog(fx.ctx, fx.sky, &f) == AGES_OK);
                test::Frame frame;
                CHECK(frame.build(fx, test::frame_input(fx.host, {0, 0, 2}, {1, 0, 0})) == AGES_OK);
                const ages_sky_f4 p = frame.constants.volumetric_fog.grid_z_params;
                const double near_m = fmax(0.1, double(start));
                CHECK(p.z == 32.0f);
                CHECK_NEAR(slice(p, (near_m + 0.095) / mpu), 0.0, 2e-3);
                CHECK_NEAR(slice(p, p.w), 64.0, 2e-3);
                CHECK_NEAR(p.w, (start + 60.0) / mpu, 1e-3 / mpu);
                double previous = slice(p, (near_m + 0.095) / mpu);
                for (int i = 1; i <= 100; ++i) {
                    const double z = (near_m + 0.095 + i * 0.59) / mpu;
                    CHECK(slice(p, z) > previous);
                    previous = slice(p, z);
                }
            }
        }
    });
    test::section("froxel grid size, presets and extreme resolutions", [] {
        test::Fixture fx(test::kYUpLeft);
        ages_sky_height_fog f = fx.fog();
        f.flags |= AGES_SKY_FOG_VOLUMETRIC;
        CHECK(fx.api->set_height_fog(fx.ctx, fx.sky, &f) == AGES_OK);
        test::Frame frame;
        ages_sky_frame_input in = test::frame_input(fx.host, {0, 0, 2}, {1, 0, 0});
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(frame.out.sizes.fog_grid_view[0] == 120 && frame.out.sizes.fog_grid_view[1] == 68 &&
              frame.out.sizes.fog_grid_view[2] == 64);

        ages_sky_quality q = fx.quality();
        CHECK(fx.api->quality_preset(fx.ctx, AGES_SKY_PRESET_LOW_END, &q) == AGES_OK);
        CHECK(fx.api->set_quality(fx.ctx, fx.sky, &q) == AGES_OK);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(frame.out.sizes.fog_grid_view[0] == 80 && frame.out.sizes.fog_grid_view[1] == 45 &&
              frame.out.sizes.fog_grid_view[2] == 48);

        q.fog_grid_pixel_size = 1; // 1920 froxels still fit
        q.fog_grid_size_z = 1;
        q.fog_depth_distribution_scale = 0.01f;
        CHECK(fx.api->set_quality(fx.ctx, fx.sky, &q) == AGES_OK);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(frame.out.sizes.fog_grid_view[0] == 1920);
        const ages_sky_f4 p = frame.constants.volumetric_fog.grid_z_params;
        CHECK(isfinite(p.x) && isfinite(p.y));
        in.viewport_width = in.buffer_width = 8000; // grows the pixel size to stay within 2048
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(frame.constants.volumetric_fog.view_grid.w == 4);
        CHECK(frame.out.sizes.fog_grid_resource[0] == 2000);
    });
    return test::done();
}
