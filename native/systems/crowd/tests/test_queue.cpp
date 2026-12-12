// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Agents stopped by closed lanes queue one behind the other and do not overlap.
#include "crowd_test_util.hpp"

using namespace crowdtest;

int main()
{
    Lib lib;
    // Two 40 m streets in a line: lane 0 runs on into lane 2.
    lib.assets({ { { 0, 0, 0 }, { 0, 0, 40 } }, { { 0, 0, 40 }, { 0, 0, 80 } } });
    const ages_crowd_world w = lib.world();

    // Close the lane ahead: the walkers on lane 0 stop at its end.
    const uint32_t lanes[1] = { 2 };
    const uint32_t lane_count = 1;
    CHECK(lib.api->lanes_set_open(lib.ctx, w, lanes, lane_count, 0) == AGES_OK);

    const auto agents = lib.spawn(w, 5, 1);
    ages_crowd_agent_type type;
    CHECK(lib.api->default_agent_type(lib.ctx, &type) == AGES_OK);

    lib.run(w, 1800);
    const auto s = lib.states(w, agents);
    ages_crowd_world_stats stats = {};
    stats.size = sizeof stats;
    CHECK(lib.api->world_stats(lib.ctx, w, &stats) == AGES_OK);
    printf("waiting %u\n", stats.waiting);
    CHECK(stats.waiting == 5);

    // Waiting agents of one lane are spaced at least a diameter apart (steering gives a little).
    float closest = 1e9f;
    uint32_t waiting = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (!(s[i].flags & AGES_CROWD_AGENT_WAITING)) continue;
        ++waiting;
        for (size_t j = i + 1; j < s.size(); ++j) {
            if (!(s[j].flags & AGES_CROWD_AGENT_WAITING)) continue;
            const float d = dist(s[i].position, s[j].position);
            if (d < closest) closest = d;
        }
    }
    CHECK(waiting == 5);
    printf("closest waiting pair %.2f (radius %.2f)\n", closest, type.radius);
    CHECK(closest > 1.7f * type.radius);

    // Opening the lanes releases the queues.
    CHECK(lib.api->lanes_set_open(lib.ctx, w, lanes, lane_count, 1) == AGES_OK);
    lib.run(w, 120);
    CHECK(lib.api->world_stats(lib.ctx, w, &stats) == AGES_OK);
    CHECK(stats.waiting == 0);
    printf("AGES-PASS crowd queue\n");
    return 0;
}
