// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Nearest lane, locations along a lane and the buffer rules.
#include "crowd_test_util.hpp"

using namespace crowdtest;

int main()
{
    Lib lib;
    lib.assets({ { { 0, 0, 0 }, { 0, 0, 30 } } });

    const ages_vec3 p[2] = { lib.space.map(1, 0, 10), lib.space.map(100, 0, 100) };
    ages_crowd_lane_location at[2];
    CHECK(lib.api->find_nearest_lanes(lib.ctx, 1, p, 2, 5.0f, nullptr, at) == AGES_OK);
    CHECK(at[0].lane != AGES_CROWD_NO_LANE && at[1].lane == AGES_CROWD_NO_LANE);
    CHECK(at[0].distance_sq < 0.3f);

    const ages_crowd_tag_filter none = { 0, 0, 1 };
    CHECK(lib.api->find_nearest_lanes(lib.ctx, 1, p, 1, 5.0f, &none, at) == AGES_OK);
    CHECK(at[0].lane == AGES_CROWD_NO_LANE);

    const ages_crowd_lane_ref refs[3] = { { 0, 12.0f }, { 0, -5.0f }, { 0, 500.0f } };
    ages_crowd_lane_location loc[3];
    CHECK(lib.api->lane_locations(lib.ctx, 1, refs, 3, loc) == AGES_OK);
    CHECK(loc[1].distance == 0.0f && fabsf(loc[2].distance - 30.0f) < 0.01f);
    CHECK(fabsf(dist(loc[1].position, loc[0].position) - 12.0f) < 0.01f);

    uint32_t n = 0;
    ages_vec3 one;
    CHECK(lib.api->lane_points(lib.ctx, 1, 0, &one, 1, &n) == AGES_ERR_BUFFER_TOO_SMALL);
    CHECK(n >= 2);

    const ages_crowd_lane_ref a = { 0, 0 }, b = { 1, 5 };
    uint32_t path[8];
    const ages_result r = lib.api->find_path(lib.ctx, 1, &a, &b, nullptr, path, 8, &n);
    if (r == AGES_ERR_UNSUPPORTED) printf("skipped: find_path is milestone 2\n");
    else CHECK(r == AGES_OK && n >= 1 && path[0] == 0 && path[n - 1] == 1);

    printf("AGES-PASS crowd query\n");
    return 0;
}
