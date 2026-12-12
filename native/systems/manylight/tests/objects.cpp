// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Handles, limits, ownership and invalid descriptors.
#include "ml_test.hpp"

using namespace test;

int main()
{
    section("manylight.objects.handles", [] {
        Fixture fx;
        const ages_manylight_light a = fx.add({5, 0, 0});
        const ages_manylight_light b = fx.add({6, 0, 0});
        CHECK(fx.api->light_destroy(fx.ctx, fx.scene, a) == AGES_OK);
        CHECK(fx.api->light_destroy(fx.ctx, fx.scene, a) == AGES_ERR_INVALID_HANDLE);
        const ages_manylight_light ids[] = {a, b};
        ages_manylight_light_desc d[] = {fx.light_desc(), fx.light_desc()};
        d[1].position = fx.host.point({7, 0, 0});
        CHECK(fx.api->lights_update(fx.ctx, fx.scene, ids, d, 2) == AGES_ERR_INVALID_HANDLE);
        Frame f;
        CHECK(f.build(fx, frame_input(fx.host)) == AGES_OK);
        CHECK_NEAR(f.lights[0].position_cr[0], fx.host.units(7.0), 1e-3); // b was still updated

        const ages_manylight_scene other = fx.create_scene();
        CHECK(fx.api->light_destroy(fx.ctx, other, b) == AGES_ERR_INVALID_HANDLE);
        CHECK(fx.api->view_destroy(fx.ctx, other, fx.view) == AGES_ERR_INVALID_HANDLE);
        CHECK(fx.api->scene_destroy(fx.ctx, fx.scene) == AGES_OK);
        CHECK(fx.api->light_destroy(fx.ctx, fx.scene, b) == AGES_ERR_INVALID_HANDLE);
        CHECK(f.build(fx, frame_input(fx.host)) == AGES_ERR_INVALID_HANDLE);
    });
    section("manylight.objects.limits", [] {
        Fixture fx;
        for (uint32_t i = 1; i < AGES_MANYLIGHT_MAX_VIEWS; ++i) {
            ages_manylight_view v = {};
            CHECK(fx.api->view_create(fx.ctx, fx.scene, &v) == AGES_OK);
        }
        ages_manylight_view v = {};
        CHECK(fx.api->view_create(fx.ctx, fx.scene, &v) == AGES_ERR_STATE);
        const ages_manylight_scene small = fx.create_scene(2);
        const ages_manylight_light_desc d = fx.light_desc();
        ages_manylight_light l = {};
        CHECK(fx.api->light_create(fx.ctx, small, &d, &l) == AGES_OK);
        CHECK(fx.api->light_create(fx.ctx, small, &d, &l) == AGES_OK);
        CHECK(fx.api->light_create(fx.ctx, small, &d, &l) == AGES_ERR_STATE);
        fx.create_scene();
        fx.create_scene();
        ages_manylight_scene_desc sd = {};
        sd.size = sizeof(sd);
        sd.version = 1;
        ages_manylight_scene s = {};
        CHECK(fx.api->scene_create(fx.ctx, &sd, &s) == AGES_ERR_STATE);
    });
    section("manylight.validation", [] {
        Fixture fx;
        ages_manylight_light l = {};
        const ages_manylight_light_desc good = fx.light_desc(AGES_MANYLIGHT_TYPE_SPOT);
        ages_manylight_light_desc d = good;
        d.position.x = NAN;
        CHECK(fx.api->light_create(fx.ctx, fx.scene, &d, &l) == AGES_ERR_INVALID_ARG);
        d = good;
        d.type = 7;
        CHECK(fx.api->light_create(fx.ctx, fx.scene, &d, &l) == AGES_ERR_INVALID_ARG);
        d = good;
        d.range = -1.0f;
        CHECK(fx.api->light_create(fx.ctx, fx.scene, &d, &l) == AGES_ERR_INVALID_ARG);
        d = good;
        d.direction = {0, 0, 0};
        CHECK(fx.api->light_create(fx.ctx, fx.scene, &d, &l) == AGES_ERR_INVALID_ARG);
        d = good;
        d.size = 8;
        CHECK(fx.api->light_create(fx.ctx, fx.scene, &d, &l) == AGES_ERR_INVALID_ARG);
        CHECK(l.id == AGES_NULL_ID);

        Frame f;
        ages_manylight_frame_input in = frame_input(fx.host);
        in.world_cr_to_clip[0] = NAN;
        CHECK(f.build(fx, in) == AGES_ERR_INVALID_ARG);
        in = frame_input(fx.host);
        memset(in.world_cr_to_clip, 0, sizeof(in.world_cr_to_clip));
        CHECK(f.build(fx, in) == AGES_ERR_INVALID_ARG);
        in = frame_input(fx.host);
        in.view_width = 0;
        CHECK(f.build(fx, in) == AGES_ERR_INVALID_ARG);
        CHECK(f.build(fx, frame_input(fx.host)) == AGES_OK);
        CHECK(f.out.state_frame_index == 0); // failed calls did not advance the view
    });
    return done();
}
