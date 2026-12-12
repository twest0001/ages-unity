// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// 1,000 mixed bodies on a height field come to rest, and over 95% sleep within
// 10 s.
#include "solver_scene.hpp"

using namespace test;

int main()
{
    constexpr int kBodies = 1000;
    static ages_phys_body bodies[kBodies];
    Phys p(space_ue());
    const ages_phys_world w = p.world();
    pile(p, w, bodies, kBodies);

    ages_phys_stats stats = {};
    stats.size = sizeof(stats);
    stats.version = AGES_PHYS_STATS_VERSION;
    int asleep = 0;
    for (int step = 1; step <= 600; ++step) {
        p.step(w);
        if (step % 60) continue;
        CHECK_OK(p.api->world_stats(p.ctx, w, &stats));
        asleep = 0;
        double fastest = 0;
        for (int i = 0; i < kBodies; ++i) {
            const ages_phys_body_state s = p.state(w, bodies[i]);
            if (s.flags & AGES_PHYS_STATE_SLEEPING) ++asleep;
            CHECK(p.up_of(s.transform.pos) > -0.5);   // nothing fell through the ground
            const double speed = sqrt(double(dot(s.linear_velocity, s.linear_velocity))) * p.unit;
            if (speed > fastest) fastest = speed;
        }
        fprintf(stderr, "pile %2d s: %4d asleep, %u contacts, %u islands, fastest %.2f m/s\n", step / 60, asleep,
                stats.contact_pairs, stats.islands, fastest);
    }
    CHECK(asleep > kBodies * 95 / 100);
    printf("AGES-PASS ages_phys_solver_pile\n");
    return 0;
}
