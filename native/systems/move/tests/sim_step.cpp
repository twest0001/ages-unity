// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Steps, slopes and ledges.
#include "sim_common.hpp"

using namespace sim_rig;

// Walks into a block of the given height and returns where the feet end up.
static double climb(double height)
{
    Rig r;
    r.floor_slab();
    toy_add_box(&r.toy, 0, height * 0.5, 6, 2, height * 0.5, 4, 0);  // from forward 2
    r.build();
    r.spawn(0, 0, 0);
    r.ticks(3);
    r.ticks(60, {0, 1});
    return r.feet();
}

// The highest the feet get climbing a flight while a perch threshold is set, which makes the floor found
// during a step up matter.
static double climb_stairs(double rise, double perch_threshold)
{
    Rig r;
    r.floor_slab();
    toy_add_stairs(&r.toy, 0, 2, rise, 0.4, 6, 2.4);
    r.config.common.perch_radius_threshold = float(perch_threshold);
    r.build();
    r.spawn(0, 0, 0);
    r.ticks(3);
    double highest = 0;
    for (int i = 0; i < 120; ++i) {
        r.ticks(1, {0, 0.4});
        if (r.feet() > highest) highest = r.feet();
    }
    return highest;
}

static void ramp(double degrees, double* height, double* forward)
{
    Rig r;
    r.floor_slab();
    toy_add_ramp(&r.toy, 0, 2, 6, degrees, 4);
    r.build();
    r.spawn(0, 0, 0);
    r.ticks(3);
    r.ticks(40, {0, 1});
    *height = r.feet();
    *forward = r.forward();
}

// Walks up five 35 cm steps with 60 cm treads, the first riser at forward 4, and
// returns where the feet end up. The start decides where in a tick each riser is
// met: just short of one, the step down lands on the very edge of the tread.
static double climb_stairs(double start)
{
    Rig r;
    r.floor_slab();
    toy_add_stairs(&r.toy, 0, 4, 0.35, 0.6, 5, 2);
    toy_add_box(&r.toy, 0, 0.875, 17, 1, 0.875, 10, 0);  // the landing, from forward 7
    r.build();
    r.spawn(0, 0, start);
    r.ticks(3);
    r.ticks(90, {0, 1});
    return r.feet();
}

static bool stays_on_ledge(double perch_threshold, double overhang)
{
    Rig r;
    toy_add_box(&r.toy, 0, -0.5, -2, 2, 0.5, 2, 0);  // top at 0, edge at forward 0
    r.config.common.use_flat_base_for_floor_checks = 0;
    r.config.common.perch_radius_threshold = float(perch_threshold);
    r.config.walking.floor_check_policy = AGES_MOVE_FLOOR_CHECK_ALWAYS;
    r.build();
    r.spawn(0, 0, overhang);
    r.ticks(30);
    return r.in_mode("walking") && r.feet() > -0.2;
}

int main()
{
    test::section("ages_move_sim_step", [] {
        NEAR(climb(0.20), 0.22, 0.01);
        NEAR(climb(0.35), 0.37, 0.01);
        NEAR(climb(0.39), 0.41, 0.01);
        NEAR(climb(0.45), 0.02, 0.01);  // refused
        NEAR(climb_stairs(0.20, 0.15), 6 * 0.20 + 0.02, 0.05);
        NEAR(climb_stairs(0.35, 0.15), 6 * 0.35 + 0.02, 0.05);

        for (const double start : {0.0, 1.0, 2.0, 2.05, 2.1}) CHECK(climb_stairs(start) > 1.7);
        // From standing, this far short of the first riser.
        for (const double gap : {0.0005, 0.005, 0.01}) CHECK(climb_stairs(4.0 - kRadius - gap) > 1.7);

        double height = 0, forward = 0;
        ramp(30, &height, &forward);
        CHECK(height > 1.0 && forward > 3.5);
        ramp(44, &height, &forward);
        CHECK(height > 1.5 && forward > 3.5);
        ramp(50, &height, &forward);
        CHECK(height < 0.5 && forward < 2.6);  // too steep

        // Centre 0.2 m past the edge: the capsule still rests on it, unless only
        // a 0.14 m perch radius counts.
        CHECK(stays_on_ledge(0.0, 0.2));
        CHECK(!stays_on_ledge(0.2, 0.2));
        CHECK(stays_on_ledge(0.2, 0.1));
    });
    return test::g_failures ? 1 : 0;
}
