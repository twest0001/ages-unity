// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Frustum culling, record contents, camera-relative positions in double, sizes.
#include "ml_test.hpp"

using namespace test;

int main()
{
    section("manylight.frame_pack.culling", [] {
        Fixture fx;
        fx.add({5, 0, 0});          // in front
        fx.add({-5, 0, 0}, 1.0);    // behind
        fx.add({5, 100, 0}, 1.0);   // far to the right
        fx.add({5, 20, 0}, 30.0);   // outside, but its range reaches in
        fx.add({5, 0, 100}, 1.0);   // far above
        Frame f;
        CHECK(f.build(fx, frame_input(fx.host)) == AGES_OK);
        CHECK(f.out.light_count == 2 && f.out.scene_light_count == 5 && f.out.lights_dropped == 0);
        CHECK(f.constants.counts[0] == 2);
    });
    section("manylight.frame_pack.records", [] {
        Fixture fx;
        fx.add({5, 1, 2}, 8.0, AGES_MANYLIGHT_TYPE_SPOT);
        Frame f;
        CHECK(f.build(fx, frame_input(fx.host)) == AGES_OK);
        const ages_manylight_gpu_light& g = f.lights[0];
        const Vec p = fx.host.scene(g.position_cr);
        CHECK_NEAR(p.x, 500.0, 1e-3);
        CHECK_NEAR(p.y, 100.0, 1e-3);
        CHECK_NEAR(p.z, 200.0, 1e-3);
        CHECK_NEAR(g.inv_range, 1.0 / 800.0, 1e-9);
        CHECK_NEAR(g.color[0], 100.0 / 1e-4, 1.0); // candela / meters_per_unit^2
        CHECK_NEAR(g.spot_cos_outer, cos(0.52359878), 1e-6);
        CHECK_NEAR(g.spot_scale, 1.0 / (cos(0.43633231) - cos(0.52359878)), 1e-3);
        CHECK((g.flags & AGES_MANYLIGHT_GPU_TYPE_MASK) == AGES_MANYLIGHT_TYPE_SPOT);
        CHECK(g.flags & AGES_MANYLIGHT_GPU_CAST_SHADOW);
        CHECK(g.flags & AGES_MANYLIGHT_GPU_SOFT);
        CHECK((g.flags >> AGES_MANYLIGHT_GPU_LAYER_SHIFT) == 0xFFFFu);
    });
    section("manylight.frame_pack.large_world", [] {
        Fixture fx;
        const Vec far_away = {1.0e6, 0, 0}; // 1000 km, in metres
        fx.add({far_away.x + 5.0, 0, 0});
        Frame f;
        CHECK(f.build(fx, frame_input(fx.host, far_away)) == AGES_OK);
        CHECK(f.out.light_count == 1);
        // The desc position is float; the subtraction is double.
        const double expected = double(fx.host.point({far_away.x + 5.0, 0, 0}).x) -
                                double(fx.host.point(far_away).x);
        CHECK_NEAR(f.lights[0].position_cr[0], expected, 1e-3);
    });
    section("manylight.frame_pack.capacity", [] {
        Fixture fx;
        for (int i = 0; i < 6; ++i) fx.add({5.0 + i, 0, 0});
        Frame f;
        CHECK(f.build(fx, frame_input(fx.host), fx.view, 4) == AGES_OK);
        CHECK(f.out.light_count == 4 && f.out.lights_dropped == 2);
    });
    section("manylight.sizes", [] {
        Fixture fx;
        Frame f;
        const ages_manylight_frame_input in = frame_input(fx.host, {0, 0, 0}, 1921, 1081);
        CHECK(f.build(fx, in) == AGES_OK);
        CHECK(f.out.downsampled_width == 961 && f.out.downsampled_height == 541);
        CHECK(f.out.sample_width == 1922 && f.out.sample_height == 1082);
        CHECK(f.out.tiles_x == 241 && f.out.tiles_y == 136);
        CHECK(f.out.visible_hash_words == 241u * 136u * 4u && f.out.hidden_hash_words == 241u * 136u * 2u);
        CHECK(f.out.grid_x == 31 && f.out.grid_y == 17 && f.out.grid_z == 32 && f.out.cell_stride == 33);
        // Slice 0 starts at the near end, slice 32 at the far end.
        CHECK_NEAR(log2(10.0) * f.constants.grid_z[1] + f.constants.grid_z[2], 0.0, 1e-3);
        CHECK_NEAR(log2(1.0e5) * f.constants.grid_z[1] + f.constants.grid_z[2], 32.0, 1e-3);

        ages_manylight_quality q = {};
        q.size = sizeof(q);
        q.version = 1;
        CHECK(fx.api->get_quality(fx.ctx, fx.scene, &q) == AGES_OK);
        q.downsample_mode = 1;
        q.samples_per_pixel = 2;
        CHECK(fx.api->set_quality(fx.ctx, fx.scene, &q) == AGES_OK);
        CHECK(f.build(fx, in) == AGES_OK);
        CHECK(f.out.downsampled_width == 961 && f.out.downsampled_height == 1081);
        CHECK(f.out.sample_width == 1922 && f.out.sample_height == 1081);
        CHECK(f.out.dirty & AGES_MANYLIGHT_DIRTY_RESOURCES);
        CHECK(f.out.history_valid == 0);
    });
    return done();
}
