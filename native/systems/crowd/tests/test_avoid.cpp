// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Head-on agents pass each other without sinking into one another.
#include "crowd_test_util.hpp"

using namespace crowdtest;

int main()
{
    Lib lib;
    lib.assets({ { { 0, 0, 0 }, { 0, 0, 40 } } });
    const ages_crowd_world w = lib.world();

    // Two lanes run opposite ways; put one agent at the near end of each.
    ages_crowd_agent_desc d[2] = {};
    for (int i = 0; i < 2; ++i) {
        d[i].type_id = 7;
        d[i].lane = uint32_t(i);
        d[i].distance = 15.0f;
        d[i].goal.kind = AGES_CROWD_GOAL_WANDER;
    }
    std::vector<ages_crowd_agent> agents(2);
    CHECK(lib.api->agents_create(lib.ctx, w, d, 2, agents.data()) == AGES_OK);

    ages_crowd_agent_type type;
    CHECK(lib.api->default_agent_type(lib.ctx, &type) == AGES_OK);
    float closest = 1e9f;
    for (int frame = 0; frame < 600; ++frame) {
        lib.run(w, 1);
        const auto s = lib.states(w, agents);
        const float gap = dist(s[0].position, s[1].position);
        if (gap < closest) closest = gap;
    }
    CHECK(closest > 2.0f * type.radius * 0.9f);
    printf("AGES-PASS crowd avoid\n");
    return 0;
}
