// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Damaged blobs with a correct hash: registration rejects them or everything
// built on them stays in bounds.
#include "cine_test.hpp"

namespace {

void rehash(std::vector<uint8_t>& blob)
{
    ages_asset_header header = {};
    memcpy(&header, blob.data(), sizeof(header));
    uint64_t h = 14695981039346656037ull;
    for (size_t i = sizeof(header); i < blob.size(); ++i) h = (h ^ blob[i]) * 1099511628211ull;
    header.content_hash = h;
    memcpy(blob.data(), &header, sizeof(header));
}

} // namespace

int main()
{
    test::section("mutated blobs", [] {
        test::Fixture fx;
        test::load_sample(fx, 1, 2);
        // Rebuild the outer blob so it can be damaged.
        test::Seq s;
        s.track(AGES_CINE_TRACK_TRANSFORM, s.binding("a"));
        const uint32_t first = s.constant(1.0);
        for (int i = 1; i < 9; ++i) s.curve({test::key(0, i, AGES_CINE_INTERP_CUBIC), test::key(900, -i)});
        s.add(0, 1000, first, 9);
        s.track(AGES_CINE_TRACK_EVENT);
        s.add(0, 1000, s.event_channel({{10, 1u, 0, 0.0f}, {20, 2u, 0, 0.0f}}), 1);
        const std::vector<uint8_t> good = fx.cook(s);

        test::Random rnd(0xC1AE);
        const uint32_t words[] = {0u, 1u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu, 65536u};
        for (int round = 0; round < 4000; ++round) {
            std::vector<uint8_t> blob = good;
            const uint32_t edits = 1u + rnd.below(4);
            for (uint32_t e = 0; e < edits; ++e) {
                const size_t body = blob.size() - sizeof(ages_asset_header);
                const size_t at = sizeof(ages_asset_header) + rnd.below(uint32_t(body - 4));
                if (rnd.below(2)) blob[at] = uint8_t(rnd.u64());
                else memcpy(&blob[at & ~size_t(3)], &words[rnd.below(6)], 4);
            }
            rehash(blob);
            if (fx.api->asset_register(fx.ctx, 3, blob.data(), blob.size()) != AGES_OK) continue;
            ages_cine_player_desc d = {};
            d.size = sizeof(d);
            d.version = 1u;
            d.asset = 3;
            ages_cine_player p = {};
            if (fx.api->player_create(fx.ctx, &d, &p) == AGES_OK) {
                fx.play(p, float(rnd.below(200)) - 100.0f, int32_t(rnd.below(3)));
                for (int step = 0; step < 4; ++step) {
                    std::vector<ages_cine_record> records(4096);
                    uint32_t n = 0;
                    const ages_result r = fx.api->advance(fx.ctx, 0.3, records.data(), uint32_t(records.size()), &n);
                    CHECK(r == AGES_OK || r == AGES_ERR_BUFFER_TOO_SMALL);
                    const ages_cine_asset_info info = fx.info(3);
                    if (info.value_count < 65536u && info.sample_count < 65536u) fx.evaluate(p);
                }
                CHECK(fx.api->player_destroy(fx.ctx, p) == AGES_OK);
            }
            CHECK(fx.api->asset_unregister(fx.ctx, 3) == AGES_OK);
        }
    });

    CHECK(test::g_live == 0);
    return test::done();
}
