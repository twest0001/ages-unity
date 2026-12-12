// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Director rule, transition, blend and pop, measured on the camera's distance
// behind the pivot (3 m "near", 6 m "far").
#include "camera_test.hpp"

int main()
{
    test::section("a tag switches the rig and the shared transition blends it", [] {
        test::Fixture fx;
        fx.move(fx.host.point(0, 0, 0));
        ages_camera_pose p = fx.frame(0.0f);
        CHECK(p.flags & AGES_CAMERA_POSE_VALID);
        CHECK(p.active_rig == ages_name_id("near"));
        CHECK_NEAR(fx.host.scene(p.position).z, -3.0, 1e-4);

        fx.move(fx.host.point(0, 0, 0), "far");
        p = fx.frame(0.25f);
        CHECK(p.active_rig == ages_name_id("far"));
        CHECK_NEAR(fx.host.scene(p.position).z, -3.75, 1e-4); // a quarter of the way
        p = fx.frame(1.0f);
        CHECK_NEAR(fx.host.scene(p.position).z, -6.0, 1e-4);

        ages_camera_debug_entry entries[8];
        uint32_t n = 0;
        CHECK(fx.api->debug_stack(fx.ctx, fx.view, entries, 8, &n) == AGES_OK);
        CHECK(n == 1u); // the full blend popped the old rig
    });
    test::section("an interrupted blend keeps both entries and stays between them", [] {
        test::Fixture fx;
        fx.move(fx.host.point(0, 0, 0));
        fx.frame(0.0f);
        fx.move(fx.host.point(0, 0, 0), "far");
        fx.frame(0.5f);
        fx.move(fx.host.point(0, 0, 0));
        const ages_camera_pose p = fx.frame(0.1f);
        CHECK(fx.host.scene(p.position).z < -3.0f && fx.host.scene(p.position).z > -6.0f);
        ages_camera_debug_entry entries[8];
        uint32_t n = 0;
        CHECK(fx.api->debug_stack(fx.ctx, fx.view, entries, 8, &n) == AGES_OK);
        CHECK(n == 3u);
    });
    return test::done();
}
