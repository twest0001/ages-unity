// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Eight views give the same poses whether the ranges are split or not.
#include "camera_test.hpp"

static std::vector<ages_camera_pose> script(uint32_t step)
{
    test::Fixture fx(true, false, false);
    const uint32_t count = 8;
    ages_camera_view views[count];
    ages_camera_context contexts[count];
    for (uint32_t i = 0; i < count; ++i) {
        ages_camera_view_desc vd = {};
        vd.size = sizeof(vd);
        vd.version = AGES_CAMERA_VIEW_DESC_VERSION;
        vd.aspect = 1.0f;
        vd.seed = i;
        CHECK(fx.api->view_create(fx.ctx, &vd, &views[i]) == AGES_OK);
        ages_camera_context_desc cd = {};
        cd.size = sizeof(cd);
        cd.version = AGES_CAMERA_CONTEXT_DESC_VERSION;
        cd.asset_id = test::kAsset;
        cd.view = views[i];
        CHECK(fx.api->context_create(fx.ctx, &cd, &contexts[i]) == AGES_OK);
    }
    std::vector<ages_camera_pose> out;
    for (int f = 0; f < 30; ++f) {
        ages_camera_frame_view fv[count];
        for (uint32_t i = 0; i < count; ++i) {
            fx.context = contexts[i];
            fx.move(fx.host.point(float(i), 0, 0.1f * float(f)), f > int(i) ? "far" : nullptr);
            fv[i] = {views[i], 1.0f, 0};
        }
        CHECK(fx.api->frame_begin(fx.ctx, 0.05f, fv, count) == AGES_OK);
        for (uint32_t i = 0; i < count; i += step)
            CHECK(fx.api->evaluate_range(fx.ctx, i, i + step < count ? i + step : count) == AGES_OK);
        for (uint32_t i = 0; i < count; i += step)
            CHECK(fx.api->resolve_range(fx.ctx, i, i + step < count ? i + step : count) == AGES_OK);
        ages_camera_pose poses[count];
        CHECK(fx.api->frame_end(fx.ctx, poses, count, nullptr, 0, nullptr) == AGES_OK);
        out.insert(out.end(), poses, poses + count);
    }
    return out;
}

int main()
{
    test::section("results do not depend on the range split", [] {
        const std::vector<ages_camera_pose> whole = script(8), split = script(3);
        CHECK(whole.size() == split.size());
        CHECK(memcmp(whole.data(), split.data(), whole.size() * sizeof(whole[0])) == 0);
    });
    return test::done();
}
