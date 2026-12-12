// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// LFO and attack/decay envelope, one step per update.
#include "tests/am_fixture.hpp"

static ages_am_generator generator(uint32_t id, int32_t kind)
{
    ages_am_generator g = {};
    g.id = id;
    g.kind = kind;
    g.frequency = 1.0f;
    g.amplitude = 1.0f;
    g.attack_time = 1.0f;
    g.decay_time = 1.0f;
    g.attack_curve = 1.0f;
    g.decay_curve = 1.0f;
    return g;
}

int main()
{
    Plugin p;
    Bank bank;
    const uint32_t plain = bank.parameter(AGES_AM_PARAM_PLAIN, 1.0f);
    bank.bus(plain, 1.0f);
    ages_am_generator lfo = generator(10, AGES_AM_GEN_LFO);
    lfo.shape = AGES_AM_LFO_UP_SAW;
    bank.generator(lfo);
    bank.bus(plain, 1.0f);
    bank.generator(generator(11, AGES_AM_GEN_AD_ENVELOPE));
    p.bank(1, bank);
    const ages_am_world w = p.world(1);

    const float saw[] = {0.0f, 0.25f, 0.5f, 0.75f, 0.75f, 0.75f}; /* one shot holds */
    const float env[] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f, 0.75f, 0.5f, 0.25f, 0.0f};
    for (int i = 0; i < 9; ++i) {
        p.update(w, 0.25);
        if (i < 6) CHECK_NEAR(p.bus(w, 1), saw[i], 1e-5);
        CHECK_NEAR(p.bus(w, 2), env[i], 1e-5);
    }
    CHECK(p.api->generator_retrigger(p.ctx, w, 10) == AGES_OK);
    p.update(w, 0.25);
    CHECK_NEAR(p.bus(w, 1), 0.0f, 1e-5);
    return 0;
}
