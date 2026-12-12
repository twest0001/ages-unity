// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A wanderer keeps moving and never leaves the streets.
#include "crowd_test_util.hpp"

using namespace crowdtest;

int main()
{
    Lib lib;
    lib.assets(Lib::block());
    const ages_crowd_world w = lib.world();
    const auto agents = lib.spawn(w, 1, 10);

    float walked = 0;
    ages_vec3 last = lib.states(w, agents)[0].position;
    for (int frame = 0; frame < 10000; ++frame) {
        lib.run(w, 1);
        const ages_crowd_agent_state s = lib.states(w, agents)[0];
        walked += dist(s.position, last);
        last = s.position;
        ages_crowd_lane_location at;
        CHECK(lib.api->find_nearest_lanes(lib.ctx, 1, &s.position, 1, 10.0f, nullptr, &at) == AGES_OK);
        CHECK(at.lane != AGES_CROWD_NO_LANE && at.distance_sq < 2.0f * 2.0f);
    }
    CHECK(walked > 100.0f);
    printf("AGES-PASS crowd follow\n");
    return 0;
}
