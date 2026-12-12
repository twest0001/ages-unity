// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "wind_foliage_test.hpp"

int main()
{
    test::section("misses, slopes, heights and alignment", [] {
        test::Fixture fx;
        ages_wind_foliage_type type = test::foliage_type(fx);
        type.height_max = 5.0f;
        const ages_wind_tile_desc d = test::tile(fx);
        ages_wind_foliage_instance in[4] = {};
        ages_wind_ground_hit hits[4] = {};
        for (int i = 0; i < 4; ++i) {
            in[i].scale = 1.0f;
            in[i].rotation = {0, 0, 0, 1};
            hits[i].position = fx.host.point({double(i), 0, 1});
            hits[i].normal = fx.host.dir({0, 0, 1});
            hits[i].hit = 1;
        }
        hits[0].hit = 0;
        hits[1].normal = fx.host.dir({1, 0, 0.1});           // too steep
        hits[2].position = fx.host.point({2, 0, 9});         // too high
        hits[3].normal = fx.host.dir({0.5, 0, 0.8660254});   // 30 degrees
        ages_transform out[4];
        uint32_t source[4], count = 0;
        REQUIRE_OK(fx.api->foliage_place(fx.ctx, &type, 1, &d, in, hits, 4, out, source, &count));
        CHECK(count == 1 && source[0] == 3);
        // The aligned up axis follows the normal.
        const ages_quat q = out[0].rot;
        const ages_vec3 v = fx.host.dir({0, 0, 1});
        const ages_vec3 t = {2 * (q.y * v.z - q.z * v.y), 2 * (q.z * v.x - q.x * v.z), 2 * (q.x * v.y - q.y * v.x)};
        const ages_vec3 r = {v.x + q.w * t.x + (q.y * t.z - q.z * t.y), v.y + q.w * t.y + (q.z * t.x - q.x * t.z),
                             v.z + q.w * t.z + (q.x * t.y - q.y * t.x)};
        const test::Vec up = fx.host.scene(r);
        CHECK_NEAR(up.x, 0.5, 1e-4);
        CHECK_NEAR(up.z, 0.8660254, 1e-4);
    });
    return test::done();
}
