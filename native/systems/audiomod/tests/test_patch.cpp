// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Patch inputs, transforms and sample-and-hold.
#include "tests/am_fixture.hpp"

int main()
{
    Plugin p;
    Bank bank;
    const uint32_t plain = bank.parameter(AGES_AM_PARAM_PLAIN, 1.0f);
    bank.bus(plain, 0.25f);
    bank.bus(plain, 0.8f);
    bank.bus(plain, 1.0f);
    bank.patch_inputs.push_back({0, 0u, {AGES_AM_CURVE_LINEAR_INV, 0.0f, 0, 0}});
    bank.patch_inputs.push_back({1, 0u, {AGES_AM_CURVE_LINEAR, 0.0f, 0, 0}});
    bank.patches.push_back({500, plain, 0u, 0, 2, 0u});
    bank.patch_inputs.push_back({2, AGES_AM_INPUT_FLAG_SAMPLE_AND_HOLD, {AGES_AM_CURVE_LINEAR, 0.0f, 0, 0}});
    bank.patches.push_back({501, plain, 0u, 2, 1, 0u});
    p.bank(1, bank);
    const ages_am_world w = p.world(1);

    CHECK(p.api->bus_set_value(p.ctx, w, 3, 0.5f, 0.0f) == AGES_OK);
    p.update(w, 0.1);
    CHECK_NEAR(p.patch(w, 500), 0.75f * 0.8f, 1e-5);
    CHECK_NEAR(p.patch(w, 501), 0.5f, 1e-5);
    CHECK(p.api->bus_set_value(p.ctx, w, 3, 1.0f, 0.0f) == AGES_OK);
    p.update(w, 0.1);
    CHECK_NEAR(p.bus(w, 3), 1.0f, 1e-5);
    CHECK_NEAR(p.patch(w, 501), 0.5f, 1e-5); /* held */
    return 0;
}
