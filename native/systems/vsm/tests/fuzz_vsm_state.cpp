// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// 10 000 damaged state blobs: no crash, and every refusal a clean ages_result.
// Most are resealed with a good CRC so that the loader's own checks are reached.
#include "tests/vsm_script.hpp"

using namespace test;

namespace {

void reseal(Bytes& b)
{
    if (b.size() < sizeof(ages_state_header)) return;
    ages_state_header h;
    memcpy(&h, b.data(), sizeof h);
    h.total_size = b.size();
    h.crc32 = ages::crc32(b.data() + sizeof h, b.size() - sizeof h);
    memcpy(b.data(), &h, sizeof h);
}

Bytes mutate(const Bytes& in, Random& rng)
{
    Bytes b = in;
    const uint32_t kind = rng.below(10);
    if (kind == 0) b.resize(rng.below(static_cast<uint32_t>(b.size())));
    else if (kind == 1) b.resize(b.size() + 1 + rng.below(64), static_cast<uint8_t>(rng.u64()));
    const uint32_t edits = 1 + rng.below(8);
    for (uint32_t i = 0; i < edits && b.size() >= 4; ++i) {
        const uint32_t at = rng.below(static_cast<uint32_t>(b.size() - 3));
        if (rng.below(2)) {
            b[at] = static_cast<uint8_t>(b[at] ^ (1u << rng.below(8)));
        } else {
            static const uint32_t words[] = { 0, 1, 2, 6, 32, 33, 8192, 65535, 0x7FFFFFFF, 0x80000000u,
                                              0x7FC00000u, 0xFFF00000u, 0xFFFFFFFFu };
            const uint32_t w = rng.below(4) ? words[rng.below(13)] : static_cast<uint32_t>(rng.u64());
            memcpy(&b[at & ~3u], &w, 4);
        }
    }
    return b;
}

void fuzz()
{
    // A small but complete state: every chunk non-empty, queued work pending.
    Vsm source;
    Script script;
    ages_vsm_config c = source.config();
    c.clipmap_first_level = 0;
    c.clipmap_last_level = 3;
    c.clipmap_first_coarse_level = -1;
    source.configure(c);
    script.views.push_back(source.view(camera(0, 0, 2)));
    script.lights.push_back(source.light(directional(0.3f, 0.1f, -1)));
    script.lights.push_back(source.light(spot_light(3, 0, 4, 12)));
    script.lights.push_back(source.light(point_light(1, -3, 3, 9)));
    for (uint32_t i = 0; i < 6; ++i) script.add_caster(source, i);
    const std::vector<ages_vsm_view_light> pairs = { { script.views[0], script.lights[0] },
                                                     { script.views[0], script.lights[1] },
                                                     { script.views[0], script.lights[2] } };
    for (int i = 0; i < 4; ++i) source.frame(pairs);
    CHECK_OK(source.api->caster_destroy(source.ctx, &script.casters[1], 1));
    const Bytes good = source.save();

    section("fuzz: 10k mutated state blobs", [&] {
        Random rng(0x5eed);
        Vsm target;
        uint32_t accepted = 0, rejected = 0;
        for (uint32_t i = 0; i < 10000; ++i) {
            Bytes b = mutate(good, rng);
            if (rng.below(16) != 0) reseal(b);
            const ages_result r = target.desc->state_load(target.ctx, b.data(), b.size());
            CHECK(r == AGES_OK || r == AGES_ERR_CORRUPT_DATA || r == AGES_ERR_VERSION ||
                  r == AGES_ERR_OUT_OF_MEMORY);
            if (r == AGES_OK) {
                ++accepted;
                // Whatever was accepted must survive a frame and a save.
                if (accepted % 4 == 0) {
                    ages_vsm_frame_desc f = { sizeof f, AGES_VSM_FRAME_DESC_VERSION, 100, 0, pairs.data(), 3, 0 };
                    ages_vsm_frame_info info;
                    if (target.api->begin_frame(target.ctx, &f, &info) == AGES_OK) {
                        for (int phase = 0; phase < 2; ++phase) {
                            ages_vsm_invalidation_info inv;
                            uint32_t n = 0;
                            if (target.api->invalidation_begin(target.ctx, phase, &inv) != AGES_OK) break;
                            std::vector<ages_vsm_invalidation_item> items(
                                inv.end_item_bound < (1u << 20) ? inv.end_item_bound : (1u << 20));
                            const ages_view v = { items.data(), items.size(), sizeof(ages_vsm_invalidation_item), 0 };
                            target.api->invalidation_end(target.ctx, phase, v, &n);
                        }
                        if (target.api->commit_setup(target.ctx, &info) == AGES_OK) target.api->end_frame(target.ctx);
                    }
                    target.save();
                }
                // Back to an empty context for the next blob.
                target.desc->shutdown(target.ctx);
                CHECK_OK(target.desc->init(host(), &target.ctx));
            } else {
                ++rejected;
            }
        }
        printf("fuzz: %u accepted, %u rejected\n", accepted, rejected);
        CHECK(rejected > 1000 && accepted > 100);
    });
}

}  // namespace

int main()
{
    fuzz();
    return finish();
}
