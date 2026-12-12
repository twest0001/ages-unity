// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Rejected banks and handles; the library must not crash or keep memory.
#include <math.h>

#include "tests/am_fixture.hpp"

static void rejected(Plugin& p, const Bank& bank)
{
    const ages_am_bank_desc d = bank.desc();
    CHECK(p.api->bank_register(p.ctx, 7, &d) == AGES_ERR_INVALID_ARG);
}

int main()
{
    Plugin p;
    Bank good;
    good.bus(good.parameter(AGES_AM_PARAM_PLAIN, 1.0f), 1.0f);
    good.mix(1, {{0, 0.5f, 0.1f, 0.1f}});

    Bank bad = good;
    bad.buses[0].parameter = 5;
    rejected(p, bad);
    bad = good;
    bad.buses[0].default_value = NAN;
    rejected(p, bad);
    bad = good;
    bad.buses.push_back(bad.buses[0]); /* duplicate id */
    rejected(p, bad);
    bad = good;
    bad.stages[0].bus = 9;
    rejected(p, bad);
    bad = good;
    bad.mixes[0].stage_count = 2;
    rejected(p, bad);
    bad = good;
    bad.parameters[0].kind = 99;
    rejected(p, bad);
    ages_am_bank_desc d = good.desc();
    d.buses = nullptr;
    CHECK(p.api->bank_register(p.ctx, 7, &d) == AGES_ERR_INVALID_ARG);

    p.bank(7, good);
    const ages_am_world w = p.world(7);
    CHECK(p.api->bank_unregister(p.ctx, 7) == AGES_ERR_STATE);
    CHECK(p.api->world_update(p.ctx, w, -1.0) == AGES_ERR_INVALID_ARG);
    CHECK(p.api->world_destroy(p.ctx, w) == AGES_OK);
    CHECK(p.api->world_update(p.ctx, w, 0.1) == AGES_ERR_INVALID_HANDLE);
    CHECK(p.api->bank_unregister(p.ctx, 7) == AGES_OK);
    return 0;
}
