// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Crouching: the capsule shrinks, speed drops, standing up needs room.
#include "sim_common.hpp"

using namespace sim_rig;

int main()
{
    test::section("ages_move_sim_stance", [] {
        Rig r;
        r.floor_slab();
        // A ceiling 1.4 m up, from forward 3 to 7: too low to stand under.
        toy_add_box(&r.toy, 0, 1.65, 5, 3, 0.25, 2, 0);
        r.build();
        r.spawn(0, 0, 0);
        r.ticks(3);
        const Input crouch_walk = {0, 1, AGES_MOVE_INPUT_WANTS_CROUCH};
        r.tick({0, 0, AGES_MOVE_INPUT_WANTS_CROUCH});
        CHECK(r.count_events(AGES_MOVE_EVENT_STANCE_CHANGED) == 1);
        CHECK((r.state().flags & AGES_MOVE_SYNC_CROUCHED) != 0);
        r.ticks(2, {0, 0, AGES_MOVE_INPUT_WANTS_CROUCH});
        NEAR(r.feet(0, 0.55), 0.0215, 0.01);  // feet stay put, the capsule is shorter
        r.ticks(60, crouch_walk);
        NEAR(r.forward_of(r.state().velocity), 2.0, 0.05);
        for (int i = 0; i < 200 && r.forward() < 5.0; ++i) r.tick(crouch_walk);
        r.ticks(20);  // stop wanting to crouch while underneath
        CHECK((r.state().flags & AGES_MOVE_SYNC_CROUCHED) != 0);
        for (int i = 0; i < 200 && r.forward() < 8.0; ++i) r.tick({0, 1});
        r.ticks(5);
        CHECK((r.state().flags & AGES_MOVE_SYNC_CROUCHED) == 0);
        NEAR(r.feet(), 0.0215, 0.01);
    });
    return test::g_failures ? 1 : 0;
}
