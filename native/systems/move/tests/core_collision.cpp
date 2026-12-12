// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Character against character: a walker stops at a stationary one, and two
// walking head-on overlap by no more than one tick of motion (each sweeps
// against the other's tick-start capsule). Off without the world flag.
#include "core_common.hpp"

using namespace rig;

namespace {

// Walks character 0 towards +x and character 1 with `other` (-1, 0 or 1), and
// returns the smallest centre distance seen.
float approach(uint32_t flags, float other)
{
    Options o;
    o.flags = flags;
    Rig r(o);
    r.make_world();
    r.add(-18, 0, 2);
    r.add(-18, 0, 6);
    float least = 100.0f;
    for (int t = 0; t < 90; ++t) {
        for (int i = 0; i < 2; ++i) {
            ages_move_input_write w = {};
            w.character = r.characters[size_t(i)];
            w.tick = AGES_MOVE_NO_TICK;
            w.input.move_input_type = AGES_MOVE_INPUT_DIRECTIONAL;
            w.input.move_input.x = i ? other : 1.0f;  // the test host faces +x
            CHECK(api()->inputs_write(r.ctx, &w, 1) == AGES_OK);
        }
        r.run_tick();
        const auto s = r.states();
        const float dx = s[1].position.x - s[0].position.x, dy = s[1].position.y - s[0].position.y;
        const float d = __builtin_sqrtf(dx * dx + dy * dy);
        if (d < least) least = d;
    }
    return least;
}

// A conservative-advancement step onto a flat top can land exactly on it; the
// sweep must still report the hit. Returns the misses over a range of heights.
int missed_floor_sweeps(int32_t kind)
{
    toy_world w;
    toy_init(&w, test::host()->space);
    toy_add_box(&w, 0, -0.5, 0, 5, 0.5, 5, 0);  // top at height 0
    int missed = 0;
    for (int i = 0; i < 400; ++i) {
        ages_move_query q = {};
        q.kind = kind;
        q.start = toy_to(toy_point(&w, 0.3, 0.9 + 0.00171 * i, 0.2));
        q.end = toy_to(toy_point(&w, 0.3, 0.1, 0.2));
        q.rotation.w = 1.0f;
        q.radius = 0.34f;
        q.half_height = 0.88f;
        q.box_half = ages_vec3{0.2393f, 0.394f, 0.2393f};  // x right, y up, z forward
        ages_move_query_result r;
        toy_query(&w, &q, &r);
        if (r.hit_count == 0) ++missed;
    }
    return missed;
}

}  // namespace

int main()
{
    test::section("ages_move_core_collision", [] {
        const float contact = 2.0f * 0.34f;
        const float still = approach(AGES_MOVE_WORLD_CHARACTER_COLLISION, 0.0f);
        CHECK(still > contact - 0.01f && still < contact + 0.05f);
        const float head_on = approach(AGES_MOVE_WORLD_CHARACTER_COLLISION, -1.0f);
        CHECK(head_on > contact - 0.2f);
        CHECK(approach(0, 0.0f) < 0.2f);  // walks straight through
        CHECK(missed_floor_sweeps(AGES_MOVE_QUERY_SWEEP_BOX) == 0);
        CHECK(missed_floor_sweeps(AGES_MOVE_QUERY_SWEEP_CAPSULE) == 0);
    });
    return test::g_failures ? 1 : 0;
}
