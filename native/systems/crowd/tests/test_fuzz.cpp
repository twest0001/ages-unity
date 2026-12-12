// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Random arguments never crash and never succeed where they must not.
#include "crowd_test_util.hpp"

using namespace crowdtest;

static uint64_t g_seed = 1;
static uint32_t next()
{
    g_seed = g_seed * 6364136223846793005ull + 1442695040888963407ull;
    return uint32_t(g_seed >> 32);
}
static float wild()
{
    const float values[] = { 0, 1, -1, 1e30f, -1e30f, NAN, INFINITY, 12.5f };
    return values[next() % 8];
}

int main()
{
    Lib lib;
    lib.assets(Lib::block());
    const ages_crowd_world w = lib.world(32);
    for (int i = 0; i < 4000; ++i) {
        ages_crowd_agent_desc d = {};
        d.type_id = next() % 3 ? 7 : next();
        d.lane = next() % 2 ? next() % 12 : AGES_CROWD_NO_LANE;
        d.distance = wild();
        d.position = { wild(), wild(), wild() };
        d.goal.kind = next() % 4;
        d.goal.lane = next() % 12;
        d.goal.desired_speed = wild();
        ages_crowd_agent agent = {};
        lib.api->agents_create(lib.ctx, w, &d, 1, &agent);
        ages_crowd_agent stale = { (uint64_t(next()) << 32) | next() };
        ages_crowd_agent_state state;
        CHECK(lib.api->agents_get(lib.ctx, w, &stale, 1, &state) == AGES_OK);
        const ages_vec3 p = { wild(), wild(), wild() };
        lib.api->agents_teleport(lib.ctx, w, &agent, &p, 1);
        if (i % 3 == 0) lib.api->agents_destroy(lib.ctx, w, &agent, 1);
        lib.api->step(lib.ctx, w, next() % 5 ? 0.03f : wild(), nullptr, 0);
        if (i % 200 == 0) lib.api->step(lib.ctx, w, 100.0f, nullptr, 0);
    }
    printf("AGES-PASS crowd fuzz\n");
    return 0;
}
