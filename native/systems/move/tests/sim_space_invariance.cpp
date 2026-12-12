// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same run in three host spaces (axes and units) gives the same motion.
#include "sim_common.hpp"

using namespace sim_rig;

static ages_space make_space(ages_vec3 up, ages_vec3 forward, ages_vec3 right, int32_t handed, float meters)
{
    ages_space s = *test::host()->space;
    s.up = up;
    s.forward = forward;
    s.right = right;
    s.handedness = handed;
    s.meters_per_unit = meters;
    return s;
}

struct Sample {
    double right, up, forward, vright, vup, vforward;
};

// Walking, a ramp, stairs, a wall, jumps, crouching and a turn.
static std::vector<Sample> run(const ages_space& space)
{
    Rig r(space);
    // The default settings and the capsule follow the unit.
    r.floor_slab();
    toy_add_ramp(&r.toy, 0, 3, 3, 30, 3);
    toy_add_stairs(&r.toy, 5, 3, 0.3, 0.8, 3, 3);
    toy_add_box(&r.toy, 9, 1, 0, 0.5, 1, 20, 0);
    r.build();
    r.spawn(0, 0, 0);
    r.spawn(5, 0, 0);
    r.spawn(8, 0, 0);
    std::vector<Sample> out;
    for (int t = 0; t < 240; ++t) {
        Input in = {0.15, t < 150 ? 1.0 : -1.0};
        if (t % 70 == 40) in.flags = AGES_MOVE_INPUT_JUMP_PRESSED | AGES_MOVE_INPUT_JUMP_JUST_PRESSED;
        if (t > 180 && t < 210) in.flags |= AGES_MOVE_INPUT_WANTS_CROUCH;
        r.tick(in);
        for (size_t i = 0; i < r.characters.size(); ++i) {
            const ages_move_sync_state s = r.state(i);
            out.push_back({r.right_of(s.position), r.up_of(s.position), r.forward_of(s.position), r.right_of(s.velocity),
                           r.up_of(s.velocity), r.forward_of(s.velocity)});
        }
    }
    return out;
}

// Largest difference over the first `ticks` ticks, relative to the distance run.
static void compare(const std::vector<Sample>& a, const std::vector<Sample>& b, size_t ticks, const char* name)
{
    CHECK(a.size() == b.size());
    double position = 0, velocity = 0;
    for (size_t i = 0; i < a.size() && i < b.size() && i < ticks * 3; ++i) {
        position = fmax(position, fmax(fabs(a[i].right - b[i].right),
                                       fmax(fabs(a[i].up - b[i].up), fabs(a[i].forward - b[i].forward))));
        velocity = fmax(velocity, fmax(fabs(a[i].vright - b[i].vright),
                                       fmax(fabs(a[i].vup - b[i].vup), fabs(a[i].vforward - b[i].vforward))));
    }
    printf("  %s, %zu ticks: position %.6f m, velocity %.6f m/s\n", name, ticks, position, velocity);
    CHECK(position <= 10.0 * 1e-4);  // 1e-4 of the 10 m or more travelled
    CHECK(velocity <= 8.0 * 1e-4);  // 1e-4 of the 8 m/s run speed
}

int main()
{
    test::section("ages_move_sim_space_invariance", [] {
        const std::vector<Sample> a = run(*test::host()->space);
        // Y up, left-handed, metres.
        compare(a, run(make_space({0, 1, 0}, {0, 0, 1}, {1, 0, 0}, AGES_HANDED_LEFT, 1.0f)), 240, "y up");
        // X up, a unit of 1/128 m: scaling by it is exact, so a length that is not
        // converted shows up.
        compare(a, run(make_space({1, 0, 0}, {0, 1, 0}, {0, 0, 1}, AGES_HANDED_RIGHT, 0.0078125f)), 240, "x up, 1/128 m");
        // Z up, left-handed, centimetres. Rounding differs, and the toy world
        // places hits only to 0.1 mm, which stair edges later magnify.
        compare(a, run(make_space({0, 0, 1}, {1, 0, 0}, {0, 1, 0}, AGES_HANDED_LEFT, 0.01f)), 100, "z up, cm");
    });
    return test::g_failures ? 1 : 0;
}
