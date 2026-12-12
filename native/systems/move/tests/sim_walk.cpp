// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Walking on flat ground: top speed, turning off the input, braking distance.
#include "sim_common.hpp"

using namespace sim_rig;

int main()
{
    test::section("ages_move_sim_walk", [] {
        Rig r;
        r.floor_slab();
        r.build();
        r.spawn(0, 0, -15);
        r.ticks(5);
        CHECK(r.in_mode("walking"));
        const double floor_height = r.feet();
        CHECK(floor_height > 0.018 && floor_height < 0.025);  // rests 1.9 to 2.4 cm up

        // From rest with full intent: 40 m/s^2, nothing else, until the limit.
        r.ticks(6, {0, 1});
        NEAR(r.forward_of(r.state().velocity), 6 * 40.0 / 60.0, 0.01);
        r.ticks(84, {0, 1});
        const double speed = r.forward_of(r.state().velocity);
        NEAR(speed, 8.0, 0.08);
        NEAR(r.right_of(r.state().velocity), 0.0, 1e-3);
        NEAR(r.feet(), floor_height, 1e-3);

        // Braking: the 5.9 rule, friction (8 * factor 2) and 40 m/s^2, then stop.
        const double from = r.forward();
        double v = speed, expected = 0.0;
        while (v > 0.0) {
            v = fmax(v - (16.0 * v + 40.0) / 60.0, 0.0);
            expected += v / 60.0;
        }
        r.ticks(60);
        NEAR(r.forward() - from, expected, expected * 0.01);
        NEAR(r.forward_of(r.state().velocity), 0.0, 1e-4);

        // Half intent gives half speed (analog_speed_proportional, on by default).
        r.ticks(90, {0.5, 0});
        NEAR(r.right_of(r.state().velocity), 4.0, 0.04);
    });
    test::section("ages_move_sim_walk_analog_5_9", [] {
        Rig r;
        r.config.common.analog_speed_proportional = 0;
        r.floor_slab();
        r.build();
        r.spawn(0, 0, -15);
        r.ticks(5);
        // Off: the 5.9 rule turns the velocity towards the intent without
        // normalising it, which scales it by 0.5 each tick, so half intent
        // settles at one tick of half acceleration, twice over.
        r.ticks(90, {0.5, 0});
        NEAR(r.right_of(r.state().velocity), 2.0 / 3.0, 0.01);
    });
    return test::g_failures ? 1 : 0;
}
