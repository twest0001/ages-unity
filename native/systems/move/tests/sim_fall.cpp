// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Falling: gravity, terminal speed, air control, landing and the jump apex.
#include "sim_common.hpp"

using namespace sim_rig;

int main()
{
    test::section("ages_move_sim_fall", [] {
        {  // terminal speed
            Rig r;
            r.build();
            r.spawn(0, 500, 0, "falling");
            r.ticks(180);
            NEAR(r.up_of(r.state().velocity), -20.0, 0.01);
            CHECK(r.in_mode("falling"));
        }
        {  // air control and landing
            Rig r;
            r.floor_slab();
            r.build();
            r.spawn(0, 6, 0, "falling");
            r.ticks(30, {0, 1});
            const double speed = r.forward_of(r.state().velocity);
            CHECK(speed > 1.0 && speed <= 8.0 * 0.4 + 0.01);  // 40 % air control
            int landed = 0;
            for (int i = 0; i < 120; ++i) {
                r.tick();
                if (r.in_mode("walking")) {
                    landed = 1;
                    break;
                }
            }
            CHECK(landed);
            NEAR(r.up_of(r.state().velocity), 0.0, 1e-3);
            r.ticks(30);
            NEAR(r.feet(), 0.0215, 0.005);
        }
        {  // jump apex, at 240 Hz so the fixed step is not what is measured
            Rig r;
            r.floor_slab();
            r.config.tick_seconds = 1.0 / 240.0;
            r.build();
            r.spawn(0, 0, 0);
            r.ticks(5);
            const double start = r.feet();
            double apex = start;
            r.tick({0, 0, AGES_MOVE_INPUT_JUMP_PRESSED | AGES_MOVE_INPUT_JUMP_JUST_PRESSED});
            CHECK(r.count_events(AGES_MOVE_EVENT_JUMPED) == 1);
            CHECK(r.in_mode("falling"));
            for (int i = 0; i < 300; ++i) {
                apex = fmax(apex, r.feet());
                r.tick();
            }
            const double expected = 5.0 * 5.0 / (2.0 * 9.81);
            NEAR(apex - start, expected, expected * 0.01);
            CHECK(r.in_mode("walking"));
            NEAR(r.feet(), start, 0.005);
        }
    });
    return test::g_failures ? 1 : 0;
}
