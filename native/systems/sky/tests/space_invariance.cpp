// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same physical scene in three engines' axes and units must give the same
// physics: km-space atmosphere constants, light transmittance, the sky-view
// frame, fog (after unit scaling), cloud shadow mapping and fog volumes.
#include "sky_test.hpp"

namespace {

using test::Vec;

const test::SpaceKind kSpaces[3] = {test::kZUpCm, test::kYUpLeft, test::kYUpRight};

void configure(const test::Fixture& fx)
{
    fx.set_sun(12, 40);
    ages_sky_atmosphere a = fx.atmosphere();
    a.placement = AGES_SKY_PLANET_TOP_AT_POSITION;
    double p[3];
    fx.host.point({100, 50, -20}, p);
    a.position = {float(p[0]), float(p[1]), float(p[2])};
    CHECK(fx.api->set_atmosphere(fx.ctx, fx.sky, &a) == AGES_OK);
}

void same_vec(Vec a, Vec b, double tol)
{
    CHECK_NEAR(a.x, b.x, tol);
    CHECK_NEAR(a.y, b.y, tol);
    CHECK_NEAR(a.z, b.z, tol);
}

} // namespace

int main()
{
    test::section("atmosphere, lights and view frame are space invariant", [] {
        test::Frame frames[3];
        Vec planet[3], camera[3], light[3], rows[3][3];
        ages_sky_rgb t[3];
        for (int s = 0; s < 3; ++s) {
            test::Fixture fx(kSpaces[s]);
            configure(fx);
            const ages_sky_frame_input in = test::frame_input(fx.host, {1500, -320, 240}, {0.7, 0.7, -0.1});
            CHECK(frames[s].build(fx, in) == AGES_OK);
            const ages_sky_gpu_constants& c = frames[s].constants;
            planet[s] = fx.host.scene(c.atmosphere.planet);
            camera[s] = fx.host.scene(c.atmosphere.sky_camera);
            light[s] = fx.host.scene(c.lights.direction[0]);
            const float* m = c.view.sky_view_lut_referential.m;
            for (int r = 0; r < 3; ++r) rows[s][r] = fx.host.scene(m[r], m[4 + r], m[8 + r]);
            const ages_vec3 d = fx.sun(12, 40).direction_to_light;
            CHECK(fx.api->light_transmittance(fx.ctx, fx.sky, &d, &t[s], 1) == AGES_OK);
        }
        for (int s = 1; s < 3; ++s) {
            same_vec(planet[0], planet[s], 1e-3); // km, 6360 km magnitude in float
            CHECK_NEAR(frames[0].constants.atmosphere.planet.w, frames[s].constants.atmosphere.planet.w, 1e-3);
            same_vec(camera[0], camera[s], 1e-3);
            same_vec(light[0], light[s], 1e-6);
            for (int r = 0; r < 3; ++r) same_vec(rows[0][r], rows[s][r], 1e-5);
            CHECK_NEAR(t[0].r, t[s].r, 1e-6);
            CHECK_NEAR(t[0].g, t[s].g, 1e-6);
            CHECK_NEAR(t[0].b, t[s].b, 1e-6);
            // Everything but the two host-axis vectors is identical.
            ages_sky_gpu_atmosphere a = frames[0].constants.atmosphere, b = frames[s].constants.atmosphere;
            a.planet = b.planet;
            a.sky_camera = b.sky_camera;
            CHECK_NEAR(a.ap_misc.y, b.ap_misc.y, 1e-9);
            a.ap_misc.y = b.ap_misc.y;
            CHECK(memcmp(&a, &b, sizeof(a)) == 0);
            CHECK_NEAR(frames[0].constants.lights.ground_transmittance[0].z,
                       frames[s].constants.lights.ground_transmittance[0].z, 1e-6);
            CHECK(frames[0].out.passes == frames[s].out.passes);
            CHECK(memcmp(&frames[0].out.sizes, &frames[s].out.sizes, sizeof(ages_sky_resource_sizes)) == 0);
        }
        // The planet is below the camera along the scene's up axis.
        CHECK(planet[0].z < -6359.0);
    });
    test::section("fog constants are equal after unit scaling", [] {
        ages_sky_gpu_height_fog h[3];
        ages_sky_gpu_volumetric_fog v[3];
        double mpu[3], camera[3], height[3];
        for (int s = 0; s < 3; ++s) {
            test::Fixture fx(kSpaces[s]);
            configure(fx);
            mpu[s] = fx.host.space.meters_per_unit;
            ages_sky_height_fog f = fx.fog();
            f.flags |= AGES_SKY_FOG_VOLUMETRIC;
            double p[3];
            fx.host.point({30, -40, 25}, p);
            f.origin = {float(p[0]), float(p[1]), float(p[2])};
            f.second_density_per_m = 0.001f;
            f.second_height_offset_m = 12.0f;
            f.start_distance_m = 4.0f;
            f.inscattering_luminance = {0.2f, 0.3f, 0.4f};
            f.directional_inscattering_luminance = {0.1f, 0.1f, 0.1f};
            f.volumetric_emissive = {2.0f, 1.0f, 0.5f};
            CHECK(fx.api->set_height_fog(fx.ctx, fx.sky, &f) == AGES_OK);
            test::Frame frame;
            CHECK(frame.build(fx, test::frame_input(fx.host, {1500, -320, 240}, {0.7, 0.7, -0.1})) == AGES_OK);
            h[s] = frame.constants.height_fog;
            v[s] = frame.constants.volumetric_fog;
            camera[s] = h[s].params.z * mpu[s];
            height[s] = h[s].params3.y * mpu[s];
        }
        for (int s = 1; s < 3; ++s) {
            const double k = mpu[s] / mpu[0];
            CHECK_NEAR(camera[s], camera[0], 1e-3);
            CHECK_NEAR(height[s], 25.0, 1e-4);
            CHECK_NEAR(h[s].params.x / h[0].params.x, k, 1e-5 * k);
            CHECK_NEAR(h[s].params.y / h[0].params.y, k, 1e-5 * k);
            CHECK_NEAR(h[s].params2.x / h[0].params2.x, k, 1e-5 * k);
            CHECK_NEAR(h[s].params.w * mpu[s], 4.0, 1e-5);
            CHECK(h[s].color.x == h[0].color.x && h[s].color.w == h[0].color.w);
            CHECK_NEAR(h[s].directional_color.x, h[0].directional_color.x, 1e-6);
            const test::Host host(kSpaces[s]), base(kSpaces[0]);
            same_vec(host.scene(h[s].directional_light), base.scene(h[0].directional_light), 1e-6);
            CHECK_NEAR(v[s].emissive.x / v[0].emissive.x, k, 1e-5 * k);
            CHECK(v[s].view_grid.x == v[0].view_grid.x && v[s].view_grid.y == v[0].view_grid.y);
            // The same depth in metres falls in the same slice.
            for (double metres = 0.5; metres < 60.0; metres += 7.0) {
                const double a = log2(metres / mpu[0] * v[0].grid_z_params.x + v[0].grid_z_params.y);
                const double b = log2(metres / mpu[s] * v[s].grid_z_params.x + v[s].grid_z_params.y);
                CHECK_NEAR(a, b, 1e-4);
            }
        }
    });
    return test::done();
}
