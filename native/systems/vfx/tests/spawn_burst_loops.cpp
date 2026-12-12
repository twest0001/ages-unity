// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bursts per loop: timing, loop count, loop limit, probability, delay and death.
#include "vfx_test.hpp"

namespace {

// Particles alive `steps` sixteenths of a second after creation.
size_t alive(ages_vfx_emitter_desc d, ages_vfx_burst b, int steps)
{
    test::Plugin p;
    CHECK(p.add_effect(1, test::Effect().add(d, {b}).blob()) == AGES_OK);
    p.spawn(1u);
    p.step(0.0625f, steps);
    return p.particles().size();
}

}  // namespace

int main()
{
    ages_vfx_emitter_desc d = test::emitter();
    d.loop_count = 3;
    const ages_vfx_burst b = test::burst(0.25f, 7);
    CHECK(alive(d, b, 3) == 0);
    CHECK(alive(d, b, 4) == 7);
    CHECK(alive(d, b, 20) == 14);
    CHECK(alive(d, b, 64) == 21);
    CHECK(alive(d, test::burst(0.25f, 7, 2), 64) == 14);
    CHECK(alive(d, test::burst(1.0f, 7), 64) == 0);  // not inside the loop

    ages_vfx_burst never = b;
    never.probability = 0.0f;
    CHECK(alive(d, never, 64) == 0);

    ages_vfx_emitter_desc delayed = d;
    delayed.loop_delay = 0.5f;
    CHECK(alive(delayed, b, 11) == 0);
    CHECK(alive(delayed, b, 12) == 7);
    // Loops of 1.5 s put the second burst at 2.25; delaying the first only, at 1.75.
    CHECK(alive(delayed, b, 35) == 7);
    CHECK(alive(delayed, b, 36) == 14);
    delayed.flags = AGES_VFX_EMITTER_DELAY_FIRST_LOOP;
    CHECK(alive(delayed, b, 27) == 7);
    CHECK(alive(delayed, b, 28) == 14);

    ages_vfx_emitter_desc brief = d;
    brief.loop_count = 1;
    brief.lifetime_min = brief.lifetime_max = 0.5f;
    CHECK(alive(brief, b, 11) == 7);
    CHECK(alive(brief, b, 12) == 0);
    return test::done("vfx spawn burst loops");
}
