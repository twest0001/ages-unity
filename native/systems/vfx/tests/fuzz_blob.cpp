// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Mutated blobs: refused, or accepted and safe to simulate.
#include "vfx_test.hpp"

int main()
{
    ages_vfx_emitter_desc d = test::emitter();
    d.spawn_rate_min = d.spawn_rate_max = 30.0f;
    d.color_curve = 0;
    test::Effect e;
    e.curves.push_back(ages_vfx_curve{});
    e.add(d, {test::burst(0.0f, 8)});
    const std::vector<uint8_t> good = e.blob();

    test::Plugin p;
    test::Rng rng;
    for (int i = 0; i < 10000; ++i) {
        std::vector<uint8_t> blob = good;
        const int edits = 1 + int(rng.next() % 4);
        for (int k = 0; k < edits; ++k) {
            const size_t at = rng.next() % (blob.size() / 4) * 4;
            const uint32_t pick[4] = {rng.next(), 0u, 0xFFFFFFFFu, 0x7F800000u};
            const uint32_t value = pick[rng.next() % 4];
            memcpy(blob.data() + at, &value, 4);
        }
        if (p.add_effect(1, blob) != AGES_OK) continue;
        const ages_vfx_instance instance = p.spawn(1u, rng.next());
        p.step(0.0625f, 3);
        size_t slots = 0;
        for (const ages_vfx_batch& b : p.batches()) slots += b.slot_count;
        if (slots <= 4096) p.particles();
        CHECK(p.vfx->instance_destroy(p.ctx, p.world, instance) == AGES_OK);
    }
    return test::done("vfx fuzz blob");
}
