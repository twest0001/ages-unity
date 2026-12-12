// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Sliding along walls, and into a corner without entering either wall.
#include "sim_common.hpp"

using namespace sim_rig;

int main()
{
    test::section("ages_move_sim_slide", [] {
        {  // along one wall
            Rig r;
            r.floor_slab();
            toy_add_box(&r.toy, 2.1, 1, 0, 0.1, 1, 30, 0);  // face at right = 2
            r.build();
            r.spawn(0, 0, -10);
            r.ticks(3);
            for (int i = 0; i < 90; ++i) {
                r.tick({0.7, 0.7});
                CHECK(r.right() <= 2.0 - kRadius + 0.005);
            }
            CHECK(r.right() > 2.0 - kRadius - 0.03);
            // Kept moving along it. Each tick turns the whole velocity back into the
            // wall, so it settles where 0.7 of it plus one tick of acceleration
            // along the wall balance.
            const double along = 40.0 / 60.0 * 0.7 / (1.0 - sqrt(0.5));
            NEAR(r.forward_of(r.state().velocity), along, along * 0.1);
            CHECK(r.forward() > -8.0);
        }
        {  // two walls closing at 60 degrees
            Rig r;
            r.floor_slab();
            toy_add_box(&r.toy, 2.1, 1, 0, 0.1, 1, 30, 0);
            toy_add_box(&r.toy, 0, 1, 4.1, 20, 1, 0.1, 0);  // face at forward = 4
            r.build();
            r.spawn(0, 0, 0);
            r.ticks(3);
            for (int i = 0; i < 120; ++i) {
                r.tick({0.7, 0.7});
                CHECK(r.right() <= 2.0 - kRadius + 0.005);
                CHECK(r.forward() <= 4.0 - kRadius + 0.005);
            }
            NEAR(r.right(), 2.0 - kRadius, 0.03);
            NEAR(r.forward(), 4.0 - kRadius, 0.03);
            CHECK(r.in_mode("walking"));
            NEAR(r.feet(), 0.0215, 0.01);
        }
        {  // an acute corner: the wall turned 30 degrees across the way
            Rig r;
            r.floor_slab();
            toy_add_box(&r.toy, 1.1, 1, 3, 0.1, 1, 3, 0);
            const uint32_t slant = toy_add_box(&r.toy, 0, 1, 4, 2, 1, 0.1, 0);
            const double half = 30.0 * 3.14159265358979323846 / 360.0;
            ages_quat& q = r.toy.boxes[slant].rotation;
            q.x = float(r.toy.up.x * sin(half));
            q.y = float(r.toy.up.y * sin(half));
            q.z = float(r.toy.up.z * sin(half));
            q.w = float(cos(half));
            r.build();
            r.spawn(0, 0, 0);
            r.ticks(3);
            for (int i = 0; i < 150; ++i) {
                r.tick({0.2, 1});
                CHECK(r.right() <= 1.0 - kRadius + 0.005);
                CHECK(r.forward() < 4.2);  // never through the slanted wall
            }
            const double right = r.right(), forward = r.forward();
            r.ticks(30, {0.2, 1});
            NEAR(r.right(), right, 0.01);  // settled, not jittering
            NEAR(r.forward(), forward, 0.01);
        }
    });
    return test::g_failures ? 1 : 0;
}
