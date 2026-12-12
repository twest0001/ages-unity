// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Layered moves and instant effects.
#include "sim_common.hpp"

using namespace sim_rig;

static void flat(Rig& r)
{
    r.floor_slab();
    r.build();
    r.spawn(0, 0, 0);
    r.ticks(3);
}

int main()
{
    test::section("ages_move_sim_moves jump-to", [] {
        Rig r;
        flat(r);
        const double start = r.feet(), forward = r.forward();
        ages_move_jump_to_params p = params<ages_move_jump_to_params>(1.0f);
        p.jump_distance = 4.0f;
        p.jump_height = 1.5f;
        p.use_actor_rotation = 1;
        r.command(AGES_MOVE_CMD_LAYERED_MOVE, AGES_MOVE_LAYERED_JUMP_TO, &p);
        double apex = 0;
        for (int i = 0; i < 60; ++i) {
            r.tick();
            apex = fmax(apex, r.feet() - start);
        }
        NEAR(apex, 1.5, 0.02);
        NEAR(r.forward() - forward, 4.0, 0.02);
        NEAR(r.feet(), start, 0.02);
    });
    test::section("ages_move_sim_moves launch", [] {
        Rig r;
        flat(r);
        ages_move_launch_params p = params<ages_move_launch_params>(0.0f);
        p.launch_velocity = r.point(0, 6, 3);
        p.force_mode = ages_name_id("falling");
        const uint32_t id = r.command(AGES_MOVE_CMD_LAYERED_MOVE, AGES_MOVE_LAYERED_LAUNCH, &p);
        CHECK(id != 0);
        r.tick();
        CHECK(r.in_mode("falling"));
        CHECK(r.count_events(AGES_MOVE_EVENT_MODE_CHANGED) == 1);
        NEAR(r.up_of(r.state().velocity), 6.0, 0.01);
        r.tick();
        CHECK(r.count_events(AGES_MOVE_EVENT_LAYERED_MOVE_ENDED) == 1);
        NEAR(r.up_of(r.state().velocity), 6.0 - 9.81 / 60.0, 0.01);
        // A finish clamp holds the speed it leaves behind.
        p.common.duration = 0.05f;
        p.common.finish_velocity_mode = AGES_MOVE_FINISH_SET_VELOCITY;
        p.common.finish_set_velocity = r.point(2, 0, 0);
        r.command(AGES_MOVE_CMD_LAYERED_MOVE, AGES_MOVE_LAYERED_LAUNCH, &p);
        r.ticks(3);
        r.tick();
        NEAR(r.right_of(r.state().velocity), 2.0, 0.2);
    });
    test::section("ages_move_sim_moves mixer", [] {
        // Two overrides: the higher priority wins; equal priorities, the older.
        for (int c = 0; c < 3; ++c) {
            Rig r;
            r.build();
            r.spawn(0, 10, 0, "flying");
            ages_move_linear_velocity_params a = params<ages_move_linear_velocity_params>(1.0f);
            ages_move_linear_velocity_params b = a;
            a.velocity = r.point(1, 0, 0);
            b.velocity = r.point(0, 0, 3);
            if (c == 1) b.common.priority = 5;
            if (c == 2) a.common.priority = 5;
            r.command(AGES_MOVE_CMD_LAYERED_MOVE, AGES_MOVE_LAYERED_LINEAR_VELOCITY, &a);
            r.tick();
            r.command(AGES_MOVE_CMD_LAYERED_MOVE, AGES_MOVE_LAYERED_LINEAR_VELOCITY, &b);
            r.ticks(2);
            NEAR(r.right_of(r.state().velocity), c == 1 ? 0.0 : 1.0, 1e-3);
            NEAR(r.forward_of(r.state().velocity), c == 1 ? 3.0 : 0.0, 1e-3);
        }
        // Additive moves sum; cancelling by tag removes them.
        Rig r;
        r.build();
        r.spawn(0, 10, 0, "flying");
        ages_move_linear_velocity_params a = params<ages_move_linear_velocity_params>(-1.0f, AGES_MOVE_MIX_ADDITIVE_VELOCITY);
        a.velocity = r.point(1, 0, 0);
        const uint32_t tag = ages_tag_id("Test.Wind");
        r.command(AGES_MOVE_CMD_LAYERED_MOVE, AGES_MOVE_LAYERED_LINEAR_VELOCITY, &a, 0, tag);
        r.command(AGES_MOVE_CMD_LAYERED_MOVE, AGES_MOVE_LAYERED_LINEAR_VELOCITY, &a, 0, tag);
        r.tick();
        NEAR(r.right_of(r.state().velocity), 2.0, 1e-3);
        r.command(AGES_MOVE_CMD_CANCEL_TAG, 0, nullptr, 0, tag);
        r.tick();
        CHECK(r.count_events(AGES_MOVE_EVENT_LAYERED_MOVE_ENDED) == 2);
    });
    test::section("ages_move_sim_moves multi-jump", [] {
        Rig r;
        r.config.character_flags = 0;  // the move does the jumping
        flat(r);
        ages_move_multi_jump_params p = params<ages_move_multi_jump_params>(-1.0f);
        p.maximum_in_air_jumps = 2;
        p.upwards_speed = 5.0f;
        r.command(AGES_MOVE_CMD_LAYERED_MOVE, AGES_MOVE_LAYERED_MULTI_JUMP, &p);  // with the first press
        const Input press = {0, 0, AGES_MOVE_INPUT_JUMP_PRESSED | AGES_MOVE_INPUT_JUMP_JUST_PRESSED};
        int jumps = 0;
        for (int t = 0; t < 120; ++t) {
            r.tick(t % 10 == 0 ? press : Input());
            if (r.up_of(r.state().velocity) > 4.99) ++jumps;  // a jump sets 5 m/s
        }
        CHECK(jumps == 3);  // from the ground, then two in the air
    });
    test::section("ages_move_sim_moves jump impulse effect", [] {
        Rig r;
        flat(r);
        ages_move_jump_effect_params p = plain_params<ages_move_jump_effect_params>();
        p.upwards_speed = 4.0f;
        r.command(AGES_MOVE_CMD_INSTANT_EFFECT, AGES_MOVE_EFFECT_JUMP_IMPULSE, &p);
        r.tick();
        CHECK(r.in_mode("falling"));
        NEAR(r.up_of(r.state().velocity), 4.0 - 9.81 / 60.0, 0.01);
    });
    test::section("ages_move_sim_moves teleport", [] {
        Rig r;
        // Two walls closer together than the character is wide.
        toy_add_box(&r.toy, 4.0, 1, 0, 0.5, 1, 3, 0);
        toy_add_box(&r.toy, 5.4, 1, 0, 0.5, 1, 3, 0);
        flat(r);
        ages_move_teleport_params p = plain_params<ages_move_teleport_params>();
        p.use_actor_rotation = 1;
        p.target_location = r.point(-3, kHalf + 0.05, 2);
        r.command(AGES_MOVE_CMD_INSTANT_EFFECT, AGES_MOVE_EFFECT_TELEPORT, &p);
        r.tick();
        CHECK(r.count_events(AGES_MOVE_EVENT_TELEPORT_SUCCEEDED) == 1);
        NEAR(r.right(), -3.0, 0.01);
        NEAR(r.forward(), 2.0, 0.01);
        p.target_location = r.point(4.7, kHalf + 0.05, 0);
        r.command(AGES_MOVE_CMD_INSTANT_EFFECT, AGES_MOVE_EFFECT_TELEPORT, &p);
        r.tick();
        CHECK(r.count_events(AGES_MOVE_EVENT_TELEPORT_FAILED) == 1);
        NEAR(r.right(), -3.0, 0.01);
    });
    test::section("ages_move_sim_moves nav walking", [] {
        Rig r;
        r.floor_slab();
        r.build();
        r.spawn(0, 0, 0, "navwalking");
        r.ticks(60, {0, 1});
        CHECK(r.in_mode("navwalking"));
        NEAR(r.forward_of(r.state().velocity), 8.0, 0.1);
        NEAR(r.feet(), 0.0, 0.03);
    });
    return test::g_failures ? 1 : 0;
}
