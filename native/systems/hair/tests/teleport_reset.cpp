// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A jump beyond teleport_distance_m snaps the guides to rest instead of flinging them.
#include "hair_test.hpp"

int main()
{
    {
        test::Fixture fx;
        for (int i = 0; i < 60; ++i) fx.step();
        fx.transform.pos.x += 1000.0f; // 10 m
        fx.step();
        CHECK(fx.stats.reset_count == 1u);
        for (const ages_hair_gpu_guide_delta& d : fx.deltas)
            CHECK(fabsf(d.delta[0]) < 1e-3f && fabsf(d.delta[1]) < 1e-3f && fabsf(d.delta[2]) < 1e-3f);
    }
    return test::done("teleport_reset");
}
