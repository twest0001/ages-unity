// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Voice cap, spawn parameters, repeatability and palette stop.
#include "tests/am_fixture.hpp"

static Bank bank_with_ambience()
{
    Bank bank;
    ages_am_layer layer = {};
    layer.id = 20;
    layer.sound_id = 7;
    layer.flags = AGES_AM_LAYER_RESPAWN;
    layer.max_voices = 2;
    layer.volume_base = 0.8f;
    layer.pitch_base = 1.0f;
    layer.spawn_delay_min = layer.spawn_delay_max = 1.0f;
    layer.distance_min = layer.distance_max = 5.0f;
    bank.layers.push_back(layer);
    bank.palette_entries.push_back({0, 0.5f, 1.0f, 0.25f, 3.0f});
    bank.palettes.push_back({30, 0, 1, 0u});
    return bank;
}

static std::vector<ages_am_command> run(Plugin& p, ages_am_world w, int steps)
{
    const ages_am_listener listener = {{0, 0, 0}, {0, 0, 1}, {0, 1, 0}};
    std::vector<ages_am_command> all;
    for (int i = 0; i < steps; ++i) {
        ages_am_command out[8];
        uint32_t n = 0;
        CHECK(p.api->ambience_update(p.ctx, w, 1.0, &listener, out, 8, &n) == AGES_OK);
        all.insert(all.end(), out, out + n);
    }
    return all;
}

int main()
{
    Plugin p;
    p.bank(1, bank_with_ambience());
    const ages_am_world a = p.world(1, 5), b = p.world(1, 5);
    CHECK(p.api->palette_start(p.ctx, a, 30) == AGES_OK);
    CHECK(p.api->palette_start(p.ctx, b, 30) == AGES_OK);
    const std::vector<ages_am_command> first = run(p, a, 20), second = run(p, b, 20);
    CHECK(first.size() == 2 && second.size() == 2); /* max_voices */
    CHECK(memcmp(first.data(), second.data(), 2 * sizeof(ages_am_command)) == 0);
    CHECK(first[0].type == AGES_AM_CMD_SPAWN && first[0].sound_id == 7);
    CHECK_NEAR(first[0].volume, 0.4f, 1e-5);
    CHECK_NEAR(first[0].fade_time, 0.25f, 1e-5);  /* first spawn: the palette's minimum */
    CHECK_NEAR(first[1].fade_time, 0.0f, 1e-5);
    CHECK_NEAR(first[0].position.z, 5.0f, 1e-4);
    CHECK(fabsf(first[0].position.y) <= 5.0f);

    CHECK(p.api->voice_ended(p.ctx, a, first[0].voice_id) == AGES_OK);
    CHECK(p.api->voice_ended(p.ctx, a, first[0].voice_id) == AGES_ERR_NOT_FOUND);
    CHECK(run(p, a, 3).size() == 1);

    CHECK(p.api->palette_stop(p.ctx, a, 30) == AGES_OK);
    const std::vector<ages_am_command> stop = run(p, a, 5);
    CHECK(stop.size() == 2);
    for (const ages_am_command& c : stop) {
        CHECK(c.type == AGES_AM_CMD_FADE_OUT);
        CHECK_NEAR(c.fade_time, 3.0f, 1e-5);
    }
    return 0;
}
