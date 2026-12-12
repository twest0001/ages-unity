// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// state_load on damaged blobs: any result, no crash, no leak. The CRC is
// recomputed so that the damage reaches the parsers.
#include <stddef.h>
#include <stdlib.h>

#include "ages/core/blob.hpp"
#include "ages/core/rng.hpp"
#include "tests/am_fixture.hpp"

int main(int argc, char** argv)
{
    const uint32_t iterations = argc > 1 ? uint32_t(strtoul(argv[1], nullptr, 10)) : 10000u;
    Bank bank;
    bank.bus(bank.parameter(AGES_AM_PARAM_PLAIN, 1.0f), 1.0f);
    bank.mix(1, {{0, 0.0f, 2.0f, 1.0f}});
    std::vector<uint8_t> blob;
    {
        Plugin p;
        p.bank(1, bank);
        const ages_am_world w = p.world(1);
        CHECK(p.api->mix_activate(p.ctx, w, 1) == AGES_OK);
        ages_am_zone zone = {};
        zone.size = sizeof zone;
        zone.version = 1;
        zone.id = 1;
        zone.flags = AGES_AM_ZONE_FLAG_ENABLED;
        zone.payload = AGES_AM_ZONE_VOLUME;
        zone.rotation = {0, 0, 0, 1};
        zone.half_extents = {1, 1, 1};
        CHECK(p.api->zone_set(p.ctx, w, &zone) == AGES_OK);
        p.update(w, 0.1);
        blob = p.save();
    }
    ages::Rng rng(1);
    const size_t header = sizeof(ages_state_header);
    for (uint32_t i = 0; i < iterations; ++i) {
        std::vector<uint8_t> bad = blob;
        const uint32_t edits = 1 + rng.next_below(8);
        for (uint32_t e = 0; e < edits; ++e)
            bad[header + rng.next_below(uint32_t(bad.size() - header))] = uint8_t(rng.next());
        const uint32_t crc = ages::crc32(bad.data() + header, bad.size() - header);
        memcpy(bad.data() + offsetof(ages_state_header, crc32), &crc, sizeof crc);
        Plugin p;
        p.bank(1, bank);
        p.desc->state_load(p.ctx, bad.data(), bad.size());
    }
    return 0;
}
