// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "camera_test.hpp"

int main()
{
    test::section("frame calls out of order are refused", [] {
        test::Fixture fx;
        const ages_camera_frame_view fv = {fx.view, 1.0f, 0};
        ages_camera_pose pose = {};
        CHECK(fx.api->evaluate_range(fx.ctx, 0, 1) == AGES_CAMERA_ERR_FRAME_ORDER);
        CHECK(fx.api->frame_end(fx.ctx, &pose, 1, nullptr, 0, nullptr) == AGES_CAMERA_ERR_FRAME_ORDER);
        CHECK(fx.api->frame_begin(fx.ctx, 0.016f, &fv, 1) == AGES_OK);
        CHECK(fx.api->frame_begin(fx.ctx, 0.016f, &fv, 1) == AGES_CAMERA_ERR_FRAME_ORDER);
        CHECK(fx.api->resolve_range(fx.ctx, 0, 1) == AGES_CAMERA_ERR_FRAME_ORDER);
        CHECK(fx.api->view_destroy(fx.ctx, fx.view) == AGES_CAMERA_ERR_FRAME_ORDER);
        CHECK(fx.api->evaluate_range(fx.ctx, 0, 1) == AGES_OK);
        CHECK(fx.api->frame_end(fx.ctx, &pose, 1, nullptr, 0, nullptr) == AGES_CAMERA_ERR_FRAME_ORDER);
        CHECK(fx.api->resolve_range(fx.ctx, 0, 1) == AGES_OK);
        CHECK(fx.api->frame_end(fx.ctx, &pose, 1, nullptr, 0, nullptr) == AGES_OK);
    });
    return test::done();
}
