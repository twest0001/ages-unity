// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Damaged blobs and states are refused or accepted whole, never crash or leak.
// Run under the sanitizer preset.
#include "flesh_fixture.hpp"

static uint32_t next(uint32_t& s)
{
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

int main()
{
    test::section("truncated and flipped asset blobs", [] {
        test::Host host;
        {
            test::World w(host);
            CHECK(w.load_asset());
            CHECK(w.api->asset_unregister(w.ctx, test::kAsset) == AGES_OK);
            test::Aligned good(w.blob);
            for (uint64_t n = 0; n < good.size; n += 37)
                CHECK(w.api->asset_register(w.ctx, 9, good.data(), n, 0) < 0);
            uint32_t seed = 1;
            for (int i = 0; i < 4000; ++i) {
                test::Aligned bad(w.blob);
                bad.data()[next(seed) % bad.size] ^= uint8_t(1u << (next(seed) % 8));
                if (w.api->asset_register(w.ctx, 9, bad.data(), bad.size, 0) == AGES_OK)
                    CHECK(w.api->asset_unregister(w.ctx, 9) == AGES_OK);
            }
        }
        CHECK(test::g_live == 0);
    });
    test::section("damaged states leave the context usable", [] {
        test::Host host;
        {
            test::World a(host);
            CHECK(a.load_asset() && a.create());
            CHECK(a.step() == AGES_OK);
            std::vector<uint8_t> state;
            const ages_writer out = test::writer(state);
            CHECK(a.desc->state_save(a.ctx, &out) == AGES_OK);
            uint32_t seed = 2;
            for (int i = 0; i < 500; ++i) {
                std::vector<uint8_t> bad = state;
                if (i & 1) bad.resize(next(seed) % bad.size());
                else bad[next(seed) % bad.size()] ^= uint8_t(1u << (next(seed) % 8));
                test::World b(host);
                b.blob = a.blob;
                CHECK(b.register_asset());
                b.desc->state_load(b.ctx, bad.data(), bad.size());
                CHECK(b.create());
            }
        }
        CHECK(test::g_live == 0);
    });
    return test::done();
}
