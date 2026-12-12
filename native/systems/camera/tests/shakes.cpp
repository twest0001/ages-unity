// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "camera_test.hpp"

int main()
{
    test::section("a wave shake is amplitude * sin(2 pi f t) and ends at its duration", [] {
        test::Fixture fx;
        fx.move(fx.host.point(0, 0, 0));
        fx.frame(0.0f);
        ages_camera_shake_params p = {};
        p.size = sizeof(p);
        p.version = AGES_CAMERA_SHAKE_PARAMS_VERSION;
        p.asset_id = test::kAsset;
        p.shake = ages_name_id("bump");
        p.scale = 2.0f;
        p.play_space = -1;
        ages_camera_shake shake = {};
        CHECK(fx.api->shake_start(fx.ctx, fx.view, &p, &shake) == AGES_OK);
        CHECK_NEAR(fx.host.scene(fx.frame(0.25f).position).y, 2.0 * 0.25 * sin(2.0 * M_PI * 0.25), 1e-4);
        CHECK_NEAR(fx.host.scene(fx.frame(0.5f).position).y, 2.0 * 0.25 * sin(2.0 * M_PI * 0.75), 1e-4);
        CHECK_NEAR(fx.host.scene(fx.frame(2.0f).position).y, 0.0, 1e-5);
        CHECK(fx.api->shake_stop(fx.ctx, shake, 1) == AGES_ERR_INVALID_HANDLE); // freed when it ended
    });
    test::section("attenuation, including inner >= outer", [] {
        CHECK_NEAR(ages_camera_epic_attenuation(6.0f, 2.0f, 10.0f, AGES_CAMERA_ATTENUATION_LINEAR), 0.5, 1e-6);
        CHECK_NEAR(ages_camera_epic_attenuation(6.0f, 2.0f, 10.0f, AGES_CAMERA_ATTENUATION_QUADRATIC), 0.25, 1e-6);
        CHECK(ages_camera_epic_attenuation(4.0f, 9.0f, 5.0f, 0) == 1.0f);
        CHECK(ages_camera_epic_attenuation(6.0f, 9.0f, 5.0f, 0) == 0.0f);
        CHECK(ages_camera_epic_attenuation(6.0f, 0.0f, 0.0f, 0) == 1.0f);
    });
    test::section("perlin noise is zero at integers and bounded", [] {
        for (int i = 0; i < 600; ++i) CHECK(ages_camera_epic_perlin1(float(i)) == 0.0f);
        for (float x = -20.0f; x < 20.0f; x += 0.037f) CHECK(fabsf(ages_camera_epic_perlin1(x)) <= 1.0f);
    });
    return test::done();
}
