// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The cloud render targets: sizes per mode, the ping-pong index, the pixel
// offset sequence, the noise index, history validity, and the cloud shadow and
// sky occlusion matrices in every host space.
#include "sky_test.hpp"

namespace {

using test::Vec;

void set_mode(const test::Fixture& fx, uint32_t mode)
{
    ages_sky_quality q = fx.quality();
    q.cloud_rt_mode = mode;
    CHECK(fx.api->set_quality(fx.ctx, fx.sky, &q) == AGES_OK);
}

void check_sequence(uint32_t mode, uint32_t trace, uint32_t reconstruct, const uint32_t* order)
{
    test::Fixture fx;
    set_mode(fx, mode);
    test::Frame frame;
    ages_sky_frame_input in = test::frame_input(fx.host, {0, 0, 2}, {1, 0, 0});
    const bool offsets = mode == 0 || mode == 2;
    uint32_t noise = 0, previous_rt = 2;
    for (uint32_t i = 0; i < 70 * trace * trace; ++i) {
        in.frame_index = i;
        CHECK(frame.build(fx, in) == AGES_OK);
        const ages_sky_gpu_clouds& c = frame.constants.clouds;
        const uint32_t id = (i + 1) % (trace * trace);
        if (i % (trace * trace) == 0) ++noise;
        const uint32_t local = order ? order[id] : id;
        CHECK(c.tracing_pixel.x == (offsets ? local % trace : 0));
        CHECK(c.tracing_pixel.y == (offsets ? local / trace : 0));
        CHECK(c.tracing_pixel.z == trace && c.tracing_pixel.w == reconstruct);
        CHECK(c.render.x == mode && c.render.z == (offsets ? noise % 64 : noise % 64 % (trace * trace)));
        CHECK(c.render.w == (i > 0 ? 1u : 0u));
        CHECK(bool(frame.out.dirty & AGES_SKY_DIRTY_CLOUD_HISTORY) == (i == 0));
        CHECK(frame.out.cloud_reconstruct_index <= 1 && frame.out.cloud_reconstruct_index != previous_rt);
        previous_rt = frame.out.cloud_reconstruct_index;
    }
}

// Column-major matrix times a point.
void project(const ages_sky_m4& m, const float p[3], double out[4])
{
    for (int r = 0; r < 4; ++r)
        out[r] = double(m.m[r]) * p[0] + double(m.m[4 + r]) * p[1] + double(m.m[8 + r]) * p[2] + m.m[12 + r];
}

} // namespace

int main()
{
    test::section("dithering order, ping-pong and noise index per mode", [] {
        const uint32_t order2[4] = {0, 2, 3, 1};
        const uint32_t order4[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
        check_sequence(0, 2, 2, order2);
        check_sequence(1, 2, 1, order2);
        check_sequence(2, 4, 1, order4);
        check_sequence(3, 1, 1, nullptr);
    });

    test::section("target sizes, upsampling override and history loss", [] {
        test::Fixture fx;
        test::Frame frame;
        ages_sky_frame_input in = test::frame_input(fx.host, {0, 0, 2}, {1, 0, 0});
        in.viewport_width = 1001;
        in.viewport_height = 701;
        const uint32_t expect[4][4] = {{960, 540, 480, 270}, {1920, 1080, 960, 540}, {1920, 1080, 480, 270},
                                       {1920, 1080, 1920, 1080}};
        for (uint32_t mode = 0; mode < 4; ++mode) {
            set_mode(fx, mode);
            CHECK(frame.build(fx, in) == AGES_OK);
            CHECK(frame.out.dirty & AGES_SKY_DIRTY_CLOUD_HISTORY);
            CHECK(frame.out.sizes.cloud_reconstruct[0] == expect[mode][0]);
            CHECK(frame.out.sizes.cloud_reconstruct[1] == expect[mode][1]);
            CHECK(frame.out.sizes.cloud_trace[0] == expect[mode][2]);
            CHECK(frame.out.sizes.cloud_trace[1] == expect[mode][3]);
            CHECK(frame.constants.clouds.render.y == (mode >= 2 ? 2u : 4u));
        }
        set_mode(fx, 0);
        CHECK(frame.build(fx, in) == AGES_OK);
        const ages_sky_gpu_clouds& c = frame.constants.clouds;
        CHECK(c.reconstruct_size.x == 501.0f && c.reconstruct_size.y == 351.0f);
        CHECK(c.trace_size.x == 251.0f && c.trace_size.y == 176.0f);
        CHECK_NEAR(c.reconstruct_uv.x, 501.0 / 960.0, 1e-6);
        CHECK_NEAR(c.reconstruct_uv.z, (501.0 - 0.51) / 960.0, 1e-6);
        CHECK(c.reprojection.x == 20.0f && c.reprojection.z == 5.0f);

        // The history carries its pre-exposure.
        in.pre_exposure = 4.0f;
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(c.render.w == 1 && c.reprojection.w == 1.0f);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(c.reprojection.w == 4.0f);

        in.flags |= AGES_SKY_FRAME_CAMERA_CUT;
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(c.render.w == 0 && (frame.out.dirty & AGES_SKY_DIRTY_CLOUD_HISTORY));
        in.flags &= ~uint32_t(AGES_SKY_FRAME_CAMERA_CUT);

        // Clouds off for a frame: the history is gone.
        ages_sky_clouds clouds = fx.clouds();
        clouds.enabled = 0;
        CHECK(fx.api->set_clouds(fx.ctx, fx.sky, &clouds) == AGES_OK);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(!(frame.out.passes & AGES_SKY_PASS_CLOUDS) && c.layer.w == 0.0f);
        CHECK(frame.out.sizes.cloud_trace[0] == 0 && frame.out.sizes.cloud_sky_ao == 0);
        clouds.enabled = 1;
        CHECK(fx.api->set_clouds(fx.ctx, fx.sky, &clouds) == AGES_OK);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(c.render.w == 0 && (frame.out.dirty & AGES_SKY_DIRTY_CLOUD_HISTORY));

        // A new noise seed asks for new volumes, once.
        CHECK(!(frame.out.dirty & AGES_SKY_DIRTY_CLOUD_NOISE));
        clouds.model.seed += 7;
        CHECK(fx.api->set_clouds(fx.ctx, fx.sky, &clouds) == AGES_OK);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(frame.out.dirty & AGES_SKY_DIRTY_CLOUD_NOISE);
        CHECK(frame.build(fx, in) == AGES_OK);
        CHECK(!(frame.out.dirty & AGES_SKY_DIRTY_CLOUD_NOISE));

        // Reflection views trace at full resolution with their own budget.
        const ages_sky_view reflection = fx.create_view(AGES_SKY_VIEW_REFLECTION);
        CHECK(c.samples.z == 96.0f && c.shadow.x == 10.0f);
        CHECK(frame.build(fx, in, reflection) == AGES_OK);
        CHECK(c.render.x == 3 && c.render.w == 0 && c.tracing_pixel.z == 1);
        CHECK(c.samples.z == 80.0f && c.shadow.x == 10.0f);
        CHECK(c.trace_size.x == 1001.0f);
    });

    test::section("layer, tracing distances and wind", [] {
        const test::SpaceKind kinds[3] = {test::kZUpCm, test::kYUpLeft, test::kYUpRight};
        for (test::SpaceKind kind : kinds) {
            test::Fixture fx(kind);
            const double mpu = fx.host.space.meters_per_unit;
            test::Frame frame;
            ages_sky_frame_input in = test::frame_input(fx.host, {200, -100, 50}, {1, 0, 0});
            CHECK(frame.build(fx, in) == AGES_OK);
            const ages_sky_gpu_clouds& c = frame.constants.clouds;
            CHECK(c.layer.x == 6360.0f && c.layer.y == 6365.0f && c.layer.z == 6375.0f && c.layer.w == 1.0f);
            const Vec center = fx.host.scene(c.layer_center_km);
            CHECK_NEAR(center.x, -0.2, 1e-3);
            CHECK_NEAR(center.y, 0.1, 1e-3);
            CHECK_NEAR(center.z, -6360.05, 1e-3);
            CHECK_NEAR(c.tracing.y * mpu, 350000.0, 0.1);
            CHECK_NEAR(c.shadow.y * mpu, 15000.0, 0.01);
            CHECK_NEAR(c.model_shape.y / mpu, 0.06, 1e-6);
            // 10 m/s along host x, advanced once per host frame.
            const float start = c.model_wind_offset.x;
            in.frame_index = 1;
            in.delta_time = 0.5f;
            CHECK(frame.build(fx, in) == AGES_OK);
            CHECK(frame.build(fx, in) == AGES_OK);
            CHECK_NEAR((c.model_wind_offset.x - start) * mpu, 5.0, 1e-3);
        }
    });

    test::section("shadow and sky occlusion matrices", [] {
        const test::SpaceKind kinds[3] = {test::kZUpCm, test::kYUpLeft, test::kYUpRight};
        double clips[3][2][4][3];
        for (int s = 0; s < 3; ++s) {
            test::Fixture fx(kinds[s]);
            const double mpu = fx.host.space.meters_per_unit;
            ages_sky_light l = fx.sun(35, 60);
            l.flags |= AGES_SKY_LIGHT_CAST_CLOUD_SHADOWS;
            CHECK(fx.api->set_lights(fx.ctx, fx.sky, &l, 1) == AGES_OK);
            test::Frame frame;
            const Vec eye = {1234, -567, 80};
            CHECK(frame.build(fx, test::frame_input(fx.host, eye, {1, 0, 0})) == AGES_OK);
            const ages_sky_gpu_clouds& c = frame.constants.clouds;
            CHECK(frame.out.passes & AGES_SKY_PASS_CLOUD_SHADOW_0);
            CHECK(frame.out.sizes.cloud_shadow_map[0] == 512 && frame.out.sizes.cloud_shadow_map[1] == 0);
            CHECK(c.shadow_map_params[0].x == 600.0f && c.shadow_map_params[0].y == 1.0f);
            CHECK(c.shadow_map_params[1].y == 0.0f);
            CHECK(c.sky_ao.w == 1.0f && c.sky_ao.z == 10.0f && c.sky_ao.x == 70.0f);
            CHECK(frame.out.sizes.cloud_sky_ao == 512);
            // 16 samples, more toward the horizon (|cos| = sin 35).
            CHECK_NEAR(c.shadow_map_params[0].w, 16.0 + 16.0 * (0.2 / sin(35.0 * M_PI / 180.0)), 0.01);

            const ages_sky_m4* to_clip[2] = {&c.shadow_map_cr_to_light_clip[0], &c.sky_ao_cr_to_clip};
            const ages_sky_m4* from_clip[2] = {&c.shadow_map_light_clip_to_cr[0], &c.sky_ao_clip_to_cr};
            const Vec points[4] = {{0, 0, 0}, {5000, 2000, 0}, {-3000, 100, 6000}, {20000, -40000, 10000}};
            for (int m = 0; m < 2; ++m) {
                for (int i = 0; i < 4; ++i) {
                    float cr[3];
                    const ages_vec3 p = fx.host.dir({(points[i].x - eye.x) / mpu, (points[i].y - eye.y) / mpu,
                                                     (points[i].z - eye.z) / mpu});
                    cr[0] = p.x, cr[1] = p.y, cr[2] = p.z;
                    double clip[4], back[4];
                    project(*to_clip[m], cr, clip);
                    CHECK(clip[3] == 1.0);
                    CHECK(fabs(clip[0]) <= 1.0 && fabs(clip[1]) <= 1.0 && clip[2] >= 0.0 && clip[2] <= 1.0);
                    for (int k = 0; k < 3; ++k) clips[s][m][i][k] = clip[k];
                    const float cp[3] = {float(clip[0]), float(clip[1]), float(clip[2])};
                    project(*from_clip[m], cp, back);
                    for (int k = 0; k < 3; ++k) CHECK_NEAR(back[k] * mpu, cr[k] * mpu, 0.5);
                }
            }
            // Reversed depth: higher points are nearer the light.
            CHECK(clips[s][0][2][2] > clips[s][0][0][2]);
            CHECK(clips[s][1][2][2] > clips[s][1][0][2]);
            // The anchor is on the ground under the camera, snapped to 20 km.
            const Vec anchor = fx.host.scene(c.shadow_map_anchor_pos[0]);
            CHECK(fabs(anchor.x * mpu) <= 11000 && fabs(anchor.y * mpu) <= 11000);
            const Vec travel = fx.host.scene(c.shadow_map_light_dir[0]);
            CHECK_NEAR(travel.z, -sin(35.0 * M_PI / 180.0), 1e-5);
        }
        for (int s = 1; s < 3; ++s)
            for (int m = 0; m < 2; ++m)
                for (int i = 0; i < 4; ++i)
                    for (int k = 0; k < 3; ++k) CHECK_NEAR(clips[s][m][i][k], clips[0][m][i][k], 1e-4);
    });
    return test::done();
}
