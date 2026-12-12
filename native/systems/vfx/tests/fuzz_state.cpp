// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Mutated state blobs: refused, or loaded and safe to step. Neither a crash nor
// a step that never returns.
#include <stddef.h>

#include "ages/core/blob.hpp"
#include "vfx_test.hpp"

int main()
{
    ages_vfx_emitter_desc d = test::emitter();
    d.spawn_rate_min = d.spawn_rate_max = 30.0f;
    const std::vector<uint8_t> effect = test::Effect().add(d, {test::burst(0.0f, 8)}).blob();

    std::vector<uint8_t> good;
    ages_vfx_world world = {};
    {
        test::Plugin a;
        CHECK(a.add_effect(1, effect) == AGES_OK);
        a.spawn(1u);
        a.spawn(1u, 2);
        a.step(0.0625f, 40);
        good = a.save();
        world = a.world;
    }
    const size_t head = sizeof(ages_state_header);
    test::Rng rng;
    for (int i = 0; i < 4000; ++i) {
        std::vector<uint8_t> blob = good;
        const size_t at = head + rng.next() % (blob.size() - head - 4);
        const uint32_t pick[4] = {rng.next(), 0u, 0xFFFFFFFFu, 0xC2D1A94Au};
        const uint32_t value = pick[rng.next() % 4];
        memcpy(blob.data() + at, &value, 4);
        // Repair the checksum so that the edit reaches the loader.
        const uint32_t crc = ages::crc32(blob.data() + head, blob.size() - head);
        memcpy(blob.data() + offsetof(ages_state_header, crc32), &crc, sizeof(crc));
        test::Plugin b(0, false);
        CHECK(b.add_effect(1, effect) == AGES_OK);
        if (b.desc->state_load(b.ctx, blob.data(), blob.size()) != AGES_OK) continue;
        // The world handle may be among the edited bytes: any code is fine here.
        b.world = world;
        ages_vfx_frame_input in = {sizeof(in), AGES_VFX_FRAME_INPUT_VERSION, 0.0625f, 0};
        ages_vfx_frame_stats stats = {};
        stats.size = sizeof(stats);
        stats.version = AGES_VFX_FRAME_STATS_VERSION;
        if (b.vfx->world_step(b.ctx, b.world, &in, &stats) != AGES_OK) continue;
        b.stats = stats;
        if (stats.slot_count <= 8192) b.particles();
    }
    // Every truncation is refused.
    for (size_t n = 0; n < good.size(); n += 7) {
        test::Plugin b(0, false);
        CHECK(b.add_effect(1, effect) == AGES_OK);
        CHECK(b.desc->state_load(b.ctx, good.data(), n) != AGES_OK);
    }
    return test::done("vfx fuzz state");
}
