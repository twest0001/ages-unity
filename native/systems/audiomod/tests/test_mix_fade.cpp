// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Attack, release and duration of a bus mix.
#include "tests/am_fixture.hpp"

int main()
{
    Plugin p;
    Bank bank;
    bank.bus(bank.parameter(AGES_AM_PARAM_PLAIN, 1.0f), 1.0f);
    bank.mix(1, {{0, 0.0f, 2.0f, 1.0f}});
    bank.mix(2, {{0, 0.0f, 0.0f, 0.0f}}, 1.0);
    p.bank(1, bank);
    const ages_am_world w = p.world(1);

    CHECK(p.api->mix_activate(p.ctx, w, 99) == AGES_ERR_NOT_FOUND);
    CHECK(p.api->mix_activate(p.ctx, w, 1) == AGES_OK);
    p.update(w, 1.0);
    CHECK_NEAR(p.bus(w, 1), 0.5f, 1e-5);
    p.update(w, 1.0);
    CHECK_NEAR(p.bus(w, 1), 0.0f, 1e-5);

    CHECK(p.api->mix_deactivate(p.ctx, w, 1) == AGES_OK);
    p.update(w, 0.5); /* the release fade starts here */
    CHECK_NEAR(p.bus(w, 1), 0.0f, 1e-5);
    p.update(w, 0.5);
    CHECK_NEAR(p.bus(w, 1), 0.5f, 1e-5);
    p.update(w, 0.5);
    CHECK_NEAR(p.bus(w, 1), 1.0f, 1e-5);
    p.update(w, 0.5);
    CHECK_NEAR(p.bus(w, 1), 1.0f, 1e-5);

    /* A timed mix releases on its own. */
    CHECK(p.api->mix_activate(p.ctx, w, 2) == AGES_OK);
    p.update(w, 0.4);
    CHECK_NEAR(p.bus(w, 1), 0.0f, 1e-5);
    for (int i = 0; i < 5; ++i) p.update(w, 0.4);
    CHECK_NEAR(p.bus(w, 1), 1.0f, 1e-5);

    /* A per-bus override and its removal. */
    CHECK(p.api->bus_set_value(p.ctx, w, 1, 0.25f, 0.0f) == AGES_OK);
    p.update(w, 0.1);
    CHECK_NEAR(p.bus(w, 1), 0.25f, 1e-5);
    CHECK(p.api->bus_clear_value(p.ctx, w, 1, 0.0f) == AGES_OK);
    for (int i = 0; i < 4; ++i) p.update(w, 0.1);
    CHECK_NEAR(p.bus(w, 1), 1.0f, 1e-5);
    return 0;
}
