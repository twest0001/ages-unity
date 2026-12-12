// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same result for any split of the RANGE phases, in any order.
#include "crowd_test_util.hpp"

using namespace crowdtest;

typedef ages_result(AGES_CALL* RangeFn)(ages_plugin_ctx*, ages_crowd_world, uint32_t, uint32_t);

static void split(const Lib& lib, ages_crowd_world w, RangeFn fn, uint32_t slots, uint32_t parts, bool reverse)
{
    for (uint32_t k = 0; k < parts; ++k) {
        const uint32_t i = reverse ? parts - 1 - k : k;
        CHECK(fn(lib.ctx, w, slots * i / parts, slots * (i + 1) / parts) == AGES_OK);
    }
}

static std::vector<ages_crowd_agent_state> simulate(uint32_t parts, bool reverse)
{
    Lib lib;
    lib.assets(Lib::block());
    const ages_crowd_world w = lib.world();
    const auto agents = lib.spawn(w, 300, 10);
    for (int frame = 0; frame < 300; ++frame) {
        if (parts == 0) {
            lib.run(w, 1);
            continue;
        }
        uint32_t n = 0;
        CHECK(lib.api->step_begin(lib.ctx, w, 1.0f / 30.0f, nullptr, 0, &n) == AGES_OK);
        split(lib, w, lib.api->lod_range, n, parts, reverse);
        CHECK(lib.api->lod_commit(lib.ctx, w) == AGES_OK);
        split(lib, w, lib.api->follow_range, n, parts, reverse);
        split(lib, w, lib.api->steer_range, n, parts, reverse);
        split(lib, w, lib.api->move_range, n, parts, reverse);
        CHECK(lib.api->step_end(lib.ctx, w) == AGES_OK);
    }
    return lib.states(w, agents);
}

int main()
{
    const auto reference = simulate(0, false);
    for (uint32_t parts : { 1u, 3u, 17u })
        for (bool reverse : { false, true })
            CHECK(same_states(reference, simulate(parts, reverse)));
    printf("AGES-PASS crowd determinism\n");
    return 0;
}
