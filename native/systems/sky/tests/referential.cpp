// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The sky-view LUT frame is orthonormal for any camera direction, including
// straight up and down, and means the same thing in every handedness.
#include "sky_test.hpp"

namespace {

using test::Vec;

void check_frame(const test::Host& host, const ages_sky_gpu_constants& c, Vec forward)
{
    const float* m = c.view.sky_view_lut_referential.m;
    Vec rows[3];
    for (int r = 0; r < 3; ++r) rows[r] = host.scene(m[r], m[4 + r], m[8 + r]);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) CHECK_NEAR(test::dot(rows[i], rows[j]), i == j ? 1.0 : 0.0, 1e-5);
    // Row 2 is the local up at the camera (scene up, near the origin).
    CHECK(rows[2].z > 0.999);
    // Normally left = forward x up (physical left). The straight-up/down
    // fallback basis of the original has the opposite handedness; the LUT is
    // written and read with the same matrix, so only orthonormality matters.
    const Vec f = test::normalize(forward);
    const double side = test::dot(test::cross(rows[0], rows[2]), rows[1]);
    CHECK_NEAR(side, fabs(f.z) > 0.999 ? -1.0 : 1.0, 1e-5);
    if (fabs(f.z) < 0.999) {
        CHECK(test::dot(rows[0], f) > 0.0); // forward row follows the camera
        CHECK_NEAR(test::dot(rows[1], f), 0.0, 1e-4);
    }
}

} // namespace

int main()
{
    test::section("orthonormal sky-view frame, including forward = +-up", [] {
        const test::SpaceKind kinds[3] = {test::kZUpCm, test::kYUpLeft, test::kYUpRight};
        for (test::SpaceKind kind : kinds) {
            test::Fixture fx(kind);
            const Vec directions[] = {{1, 0, 0},  {0, 1, 0},   {-1, -2, 0.5}, {0, 0, 1},
                                      {0, 0, -1}, {0.01, 0, 1}, {0.05, 0, -1},  {0.3, 0.2, 0.93}};
            test::Random rng(7);
            test::Frame frame;
            for (const Vec& d : directions) {
                CHECK(frame.build(fx, test::frame_input(fx.host, {0, 0, 2}, d)) == AGES_OK);
                check_frame(fx.host, frame.constants, d);
            }
            for (int i = 0; i < 200; ++i) {
                const Vec d = {rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)};
                if (test::dot(d, d) < 0.01) continue;
                CHECK(frame.build(fx, test::frame_input(fx.host, {0, 0, 2}, d)) == AGES_OK);
                check_frame(fx.host, frame.constants, d);
            }
        }
    });
    test::section("camera below the ground snaps 5 m above it", [] {
        test::Fixture fx(test::kYUpLeft);
        test::Frame frame;
        CHECK(frame.build(fx, test::frame_input(fx.host, {0, 0, -500}, {1, 0, 0})) == AGES_OK);
        CHECK_NEAR(frame.constants.atmosphere.planet.w, 6360.005, 1e-3);
        CHECK(frame.build(fx, test::frame_input(fx.host, {0, 0, 5000}, {1, 0, 0})) == AGES_OK);
        CHECK_NEAR(frame.constants.atmosphere.planet.w, 6365.0, 1e-3);
    });
    return test::done();
}
