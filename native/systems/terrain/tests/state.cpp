// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Save, load into a fresh plugin, save again: same bytes, handles and heights.
// Truncated and damaged blobs fail cleanly.
#include "terrain_test.hpp"

int main()
{
    test::Fixture a;
    ages_terrain_view_desc vd = {};
    vd.size = sizeof(vd);
    vd.version = AGES_TERRAIN_VIEW_DESC_VERSION;
    ages_terrain_view view;
    CHECK(a.api->view_create(a.ctx, a.terrain, &vd, &view) == AGES_OK);
    ages_terrain_brush b = a.brush(AGES_TERRAIN_BRUSH_NOISE, 15, 15, 9, 3);
    b.noise_scale = 4;
    b.seed = 5;
    ages_terrain_dirty d;
    CHECK(a.api->edit_apply(a.ctx, a.terrain, &b, &d) == AGES_OK);
    const std::vector<uint8_t> blob = a.save();

    test::Fixture loaded(true, false);
    CHECK(loaded.desc->state_load(loaded.ctx, blob.data(), blob.size()) == AGES_OK);
    loaded.terrain = a.terrain;
    CHECK(loaded.read_heights() == a.read_heights());
    CHECK(loaded.save() == blob);
    CHECK(loaded.api->view_destroy(loaded.ctx, loaded.terrain, view) == AGES_OK);

    test::Fixture fuzz(true, false);
    uint32_t random = 1;
    for (uint32_t i = 0; i < 400; ++i) {
        std::vector<uint8_t> bad = blob;
        random = random * 1664525u + 1013904223u;
        if (i & 1u) bad.resize(random % blob.size());
        else bad[sizeof(ages_state_header) + random % (blob.size() - sizeof(ages_state_header))] ^= uint8_t(1u << (i % 8u));
        const ages_result r = fuzz.desc->state_load(fuzz.ctx, bad.data(), bad.size());
        CHECK(r != AGES_OK); // the CRC covers everything after the header
    }
    CHECK(fuzz.desc->state_load(fuzz.ctx, blob.data(), blob.size()) == AGES_OK); // still empty and usable
    return 0;
}
