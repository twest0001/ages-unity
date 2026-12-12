// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Unit conversion and mix rule of every parameter kind (DESIGN section 2.1).
#include "tests/am_fixture.hpp"

int main()
{
    struct Case {
        int32_t kind;
        float value, lo, hi, unit, def, a, b, mixed;
    };
    const Case cases[] = {
        {AGES_AM_PARAM_PLAIN, 0.5f, 0, 1, 0.5f, 1.0f, 0.5f, 0.5f, 0.25f},
        {AGES_AM_PARAM_SCALED, 0.25f, 10, 20, 12.5f, 1.0f, 0.5f, 0.8f, 0.4f},
        {AGES_AM_PARAM_VOLUME, 0.5f, -100, 0, -6.0206f, 1.0f, 0.5f, 0.5f, 0.25f},
        {AGES_AM_PARAM_BIPOLAR, 0.75f, -12, 12, 6.0f, 0.5f, 0.75f, 0.6f, 0.85f},
        {AGES_AM_PARAM_LPF, 0.5f, 20, 20000, 632.456f, 1.0f, 0.6f, 0.3f, 0.3f},
        {AGES_AM_PARAM_HPF, 0.5f, 20, 20000, 632.456f, 0.0f, 0.6f, 0.3f, 0.6f},
        {AGES_AM_PARAM_ADDITIVE, 0.25f, 0, 8, 2.0f, 0.0f, 0.25f, 0.5f, 0.75f},
    };
    for (const Case& c : cases) {
        Plugin p;
        Bank bank;
        const uint32_t plain = bank.parameter(c.kind, c.value, c.lo, c.hi);
        const uint32_t mixer = bank.parameter(c.kind, c.def, c.lo, c.hi);
        bank.bus(plain, c.value);
        bank.bus(mixer, c.def);
        bank.mix(1, {{1, c.a, 0.0f, 0.0f}});
        bank.mix(2, {{1, c.b, 0.0f, 0.0f}});
        p.bank(1, bank);
        const ages_am_world w = p.world(1);
        p.update(w, 0.01);
        CHECK_NEAR(p.read(w, AGES_AM_VALUE_BUS, 1).unit, c.unit, 0.01);
        CHECK(p.api->mix_activate(p.ctx, w, 1) == AGES_OK);
        CHECK(p.api->mix_activate(p.ctx, w, 2) == AGES_OK);
        p.update(w, 0.01);
        CHECK_NEAR(p.bus(w, 2), c.mixed, 1e-5);
    }
    return 0;
}
