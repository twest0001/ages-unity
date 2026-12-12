// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// bank_register on damaged descriptions: any result, no crash, no leak.
#include <stdlib.h>

#include "ages/core/rng.hpp"
#include "tests/am_fixture.hpp"

template <class T>
static void damage(std::vector<T>& items, ages::Rng& rng)
{
    if (items.empty() || rng.next_below(3)) return;
    uint8_t* bytes = reinterpret_cast<uint8_t*>(items.data());
    bytes[rng.next_below(uint32_t(items.size() * sizeof(T)))] = uint8_t(rng.next());
}

int main(int argc, char** argv)
{
    const uint32_t iterations = argc > 1 ? uint32_t(strtoul(argv[1], nullptr, 10)) : 10000u;
    ages::Rng rng(2);
    Plugin p;
    for (uint32_t i = 0; i < iterations; ++i) {
        Bank bank;
        bank.bus(bank.parameter(AGES_AM_PARAM_VOLUME, 1.0f, -100.0f, 0.0f), 1.0f);
        bank.mix(1, {{0, 0.0f, 1.0f, 1.0f}});
        bank.patch_inputs.push_back({0, 0u, {AGES_AM_CURVE_LINEAR, 1.0f, 0, 0}});
        bank.patches.push_back({5, 0, 0u, 0, 1, 0u});
        damage(bank.parameters, rng);
        damage(bank.buses, rng);
        damage(bank.mixes, rng);
        damage(bank.stages, rng);
        damage(bank.patches, rng);
        damage(bank.patch_inputs, rng);
        const ages_am_bank_desc d = bank.desc();
        if (p.api->bank_register(p.ctx, 1, &d) != AGES_OK) continue;
        const ages_am_world_desc wd = {sizeof(ages_am_world_desc), 1u, 1u, 1u};
        ages_am_world w = {};
        CHECK(p.api->world_create(p.ctx, &wd, &w) == AGES_OK);
        p.api->mix_activate(p.ctx, w, bank.mixes[0].id);
        CHECK(p.api->world_update(p.ctx, w, 0.1) == AGES_OK);
        CHECK(p.api->world_destroy(p.ctx, w) == AGES_OK);
        CHECK(p.api->bank_unregister(p.ctx, 1) == AGES_OK);
    }
    return 0;
}
