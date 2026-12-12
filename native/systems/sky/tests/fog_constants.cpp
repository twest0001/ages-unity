// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Height-fog and volumetric-fog constants against the documented formula:
// density(h) = density * 2^(-falloff * (h - fog_height)), with the observer
// height limited and the exponent held to [-125, 126].
#include "sky_test.hpp"

namespace {

const double kMpu = 0.01; // the Z-up centimetre host

void near_rel(double got, double expect)
{
    CHECK_NEAR(got, expect, fabs(expect) * 1e-5 + 1e-44);
}

ages_sky_gpu_height_fog height_fog(const test::Fixture& fx, const ages_sky_height_fog& f, double camera_height_m)
{
    CHECK(fx.api->set_height_fog(fx.ctx, fx.sky, &f) == AGES_OK);
    test::Frame frame;
    CHECK(frame.build(fx, test::frame_input(fx.host, {0, 0, camera_height_m}, {1, 0, 0})) == AGES_OK);
    return frame.constants.height_fog;
}

} // namespace

int main()
{
    test::section("collapsed densities, observer limit and exponent clamps", [] {
        test::Fixture fx;
        ages_sky_height_fog f = fx.fog();
        double origin[3];
        fx.host.point({0, 0, 20}, origin);
        f.origin = {float(origin[0]), float(origin[1]), float(origin[2])};
        f.density_per_m = 0.01f;
        f.height_falloff_per_m = 0.02f;
        f.second_density_per_m = 0.004f;
        f.second_height_falloff_per_m = 0.05f;
        f.second_height_offset_m = 30.0f;
        const double d1 = 0.01f * kMpu, d2 = 0.004f * kMpu;

        ages_sky_gpu_height_fog g = height_fog(fx, f, 100);
        near_rel(g.params.x, d1 * pow(2.0, -0.02f * 80.0));
        near_rel(g.params.y, 0.02f * kMpu);
        near_rel(g.params.z, (20.0 + 655.36) / kMpu);
        near_rel(g.params2.x, d2 * pow(2.0, -0.05f * 50.0));
        near_rel(g.params2.y, 0.05f * kMpu);
        near_rel(g.params2.z, d2);
        near_rel(g.params2.w, 50.0 / kMpu);
        near_rel(g.params3.x, d1);
        near_rel(g.params3.y, 20.0 / kMpu);

        // High above: the observer is held 655.36 m above the lowest layer.
        g = height_fog(fx, f, 5000);
        near_rel(g.params.x, d1 * pow(2.0, -0.02f * 655.36));
        near_rel(g.params2.x, d2 * pow(2.0, -0.05f * 625.36));

        // A layer without density does not limit the observer.
        f.density_per_m = 0.0f;
        g = height_fog(fx, f, 5000);
        near_rel(g.params.z, (50.0 + 655.36) / kMpu);
        CHECK(g.params.x == 0.0f);

        // Exponent clamps.
        f.density_per_m = 0.01f;
        f.height_falloff_per_m = 0.2f;
        f.second_density_per_m = 0.0f;
        g = height_fog(fx, f, 5000); // -0.2 * 655.36 = -131
        near_rel(g.params.x, d1 * pow(2.0, -125.0));
        g = height_fog(fx, f, -5000); // +1004
        near_rel(g.params.x, d1 * pow(2.0, 126.0));
    });

    test::section("distances, opacity, directional inscattering and match mode", [] {
        test::Fixture fx;
        fx.set_sun(30);
        ages_sky_height_fog f = fx.fog();
        f.max_opacity = 0.75f;
        f.start_distance_m = 3.0f;
        f.cutoff_distance_m = 900.0f;
        f.end_distance_m = 400.0f;
        f.inscattering_luminance = {1.0f, 2.0f, 3.0f};
        f.directional_inscattering_luminance = {4.0f, 5.0f, 6.0f};
        f.directional_inscattering_exponent = 8.0f;
        ages_sky_gpu_height_fog g = height_fog(fx, f, 2);
        near_rel(g.params.w, 3.0 / kMpu);
        near_rel(g.params3.w, 900.0 / kMpu);
        near_rel(g.inscattering_texture.w, 400.0 / kMpu);
        CHECK_NEAR(g.color.w, 0.25, 1e-6);
        CHECK(g.color.x == 1.0f && g.color.z == 3.0f && g.params3.z == 0.0f);
        near_rel(g.directional_light.w, 100.0 / kMpu);
        near_rel(g.directional_color.x, 4.0 * 10.0); // white 10 lux sun: luminance 10
        near_rel(g.directional_color.z, 6.0 * 10.0);
        CHECK(g.directional_color.w == 8.0f);
        near_rel(g.inscattering_texture.x, kMpu / 990.0);
        near_rel(g.inscattering_texture.y, -10.0 / 990.0);
        CHECK(g.volumetric.w == 0.0f); // volumetric fog is off by default
        CHECK(g.volumetric_albedo.x == 0.0f);

        // Without the fog-sun flag there is no directional lobe.
        ages_sky_light l = fx.sun(30);
        l.flags &= ~uint32_t(AGES_SKY_LIGHT_FOG_SUN);
        CHECK(fx.api->set_lights(fx.ctx, fx.sky, &l, 1) == AGES_OK);
        g = height_fog(fx, f, 2);
        CHECK(g.directional_light.w == -1.0f);

        fx.set_sun(30);
        f.flags |= AGES_SKY_FOG_MATCH_VOLUMETRIC;
        f.volumetric_emissive = {0.5f, 0.25f, 0.125f};
        f.volumetric_albedo = {0.9f, 0.8f, 0.7f};
        g = height_fog(fx, f, 2);
        CHECK(g.color.x == 0.5f && g.color.z == 0.125f);
        CHECK(g.directional_light.w == 0.0f && g.directional_color.w == 1.0f && g.directional_color.x == 0.0f);
        CHECK_NEAR(g.volumetric_albedo.y, 0.8, 1e-6);
    });

    test::section("volumetric constants, jitter and history", [] {
        test::Fixture fx;
        fx.set_sun(30);
        ages_sky_height_fog f = fx.fog();
        f.flags |= AGES_SKY_FOG_VOLUMETRIC | AGES_SKY_FOG_OVERRIDE_LIGHT_COLORS;
        f.volumetric_start_distance_m = 5.0f;
        f.volumetric_near_fade_in_distance_m = 2.0f;
        f.volumetric_scattering_distribution = 0.4f;
        f.volumetric_emissive = {100.0f, 0.0f, 0.0f};
        f.volumetric_albedo = {0.9f, 0.8f, 0.7f};
        f.volumetric_extinction_scale = 1.5f;
        f.inscattering_luminance = {1.0f, 2.0f, 3.0f};
        f.directional_inscattering_luminance = {4.0f, 5.0f, 6.0f};
        CHECK(fx.api->set_height_fog(fx.ctx, fx.sky, &f) == AGES_OK);

        ages_sky_frame_input in = test::frame_input(fx.host, {0, 0, 2}, {1, 0, 0}, 5);
        in.viewport_width = 960;
        in.viewport_height = 540;
        test::Frame frame;
        CHECK(frame.build(fx, in) == AGES_OK);
        const ages_sky_gpu_volumetric_fog& v = frame.constants.volumetric_fog;
        const ages_sky_gpu_height_fog& g = frame.constants.height_fog;
        CHECK(frame.out.passes & AGES_SKY_PASS_VOLUMETRIC_FOG);
        CHECK(frame.out.dirty & AGES_SKY_DIRTY_FOG_HISTORY);
        CHECK(g.volumetric.w == 1.0f);
        near_rel(g.volumetric.x, 5.0 / kMpu);
        near_rel(g.volumetric.y, kMpu / 2.0);
        CHECK_NEAR(g.volumetric.z, 0.4, 1e-6);
        near_rel(g.volumetric_albedo.w, 65.0 / kMpu);
        CHECK(v.view_grid.x == 60 && v.view_grid.y == 34 && v.view_grid.z == 64 && v.view_grid.w == 16);
        CHECK(v.resource_grid.x == 120 && v.resource_grid.y == 68 && v.resource_grid.w == 4);
        CHECK(frame.out.sizes.fog_grid_resource[0] == 120 && frame.out.sizes.fog_grid_view[1] == 34);
        near_rel(v.grid_z_params.w, 65.0 / kMpu);
        near_rel(v.sv_pos_to_volume_uv.x, 1.0 / 1920.0);
        near_rel(v.sv_pos_to_volume_uv.z, (960.0 - 9.0) / 1920.0);
        near_rel(v.sv_pos_to_volume_uv.w, (544.0 - 9.0) / 1088.0);
        CHECK(v.prev_uv_max.z == 0.0f);
        CHECK(v.inscattering.y == 2.0f);
        near_rel(v.directional_inscattering.y, 5.0 * 10.0);
        CHECK(v.directional_inscattering.w == 1.5f);
        near_rel(v.emissive.x, 100.0 * 0.01 * kMpu); // per cm = UI / 10000
        CHECK(v.emissive.w == 1.0f);
        CHECK_NEAR(v.albedo.z, 0.7, 1e-6);
        CHECK(v.depth_offset.x == 0.5f && v.depth_offset.y == 1.0f);
        CHECK_NEAR(v.depth_offset.z, 0.01, 1e-8);
        CHECK(v.depth_offset.w == 0.0f); // no local fog volumes
        // Halton (2, 3, 5) of frames 5, 4, 3, 2.
        const double halton[4][3] = {{0.625, 7.0 / 9.0, 0.04},
                                     {0.125, 4.0 / 9.0, 0.8},
                                     {0.75, 1.0 / 9.0, 0.6},
                                     {0.25, 2.0 / 3.0, 0.4}};
        for (int i = 0; i < 4; ++i) {
            CHECK_NEAR(v.jitter[i].x, halton[i][0], 1e-6);
            CHECK_NEAR(v.jitter[i].y, halton[i][1], 1e-6);
            CHECK_NEAR(v.jitter[i].z, halton[i][2], 1e-6);
        }
        CHECK(v.jitter[4].x == 0.0f);

        // Second frame: history is valid and carries the previous frame's values.
        in.frame_index = 6;
        in.pre_exposure = 2.0f;
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK_NEAR(v.prev_uv_max.z, 0.9, 1e-6);
        CHECK_NEAR(v.prev_uv_max.x, 0.5, 1e-6);
        CHECK_NEAR(v.prev_uv_max.y, 0.5, 1e-6);
        CHECK(v.prev_uv_max.w == 1.0f);
        CHECK(!(frame.out.dirty & AGES_SKY_DIRTY_FOG_HISTORY));

        // A camera cut drops it.
        in.frame_index = 7;
        in.flags |= AGES_SKY_FRAME_CAMERA_CUT;
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(v.prev_uv_max.z == 0.0f && (frame.out.dirty & AGES_SKY_DIRTY_FOG_HISTORY));
        in.flags &= ~uint32_t(AGES_SKY_FRAME_CAMERA_CUT);

        // So does a frame without the pass, and a new froxel grid.
        in.flags &= ~uint32_t(AGES_SKY_FRAME_FOG_SHOW);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(!(frame.out.passes & (AGES_SKY_PASS_VOLUMETRIC_FOG | AGES_SKY_PASS_HEIGHT_FOG)));
        CHECK(g.directional_light.w == -1.0f && g.volumetric.w == 0.0f && v.view_grid.x == 0);
        in.flags |= AGES_SKY_FRAME_FOG_SHOW;
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(frame.out.dirty & AGES_SKY_DIRTY_FOG_HISTORY);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(!(frame.out.dirty & AGES_SKY_DIRTY_FOG_HISTORY));
        in.buffer_width = 2560;
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK((frame.out.dirty & AGES_SKY_DIRTY_FOG_HISTORY) && (frame.out.dirty & AGES_SKY_DIRTY_RESOURCES));

        // Without temporal reprojection the sample sits at the froxel centre.
        ages_sky_quality q = fx.quality();
        q.fog_flags &= ~uint32_t(AGES_SKY_VFOG_TEMPORAL_REPROJECTION);
        CHECK(fx.api->set_quality(fx.ctx, fx.sky, &q) == AGES_OK);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(v.jitter[0].x == 0.5f && v.jitter[0].z == 0.5f && v.prev_uv_max.z == 0.0f);
        CHECK(v.resource_grid.w == 1);
    });
    return test::done();
}
