// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Damaged blobs never crash. The content hash is recomputed after each mutation
// so that the structural checks behind it are reached.
#include "hair_test.hpp"

#include "ages/ages_anim_types.h"

namespace {

void rehash(test::Bytes& b)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = sizeof(ages_asset_header); i < b.size(); ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    memcpy(b.data() + offsetof(ages_asset_header, content_hash), &h, sizeof(h));
}

} // namespace

int main()
{
    {
        test::Fixture fx(false);
        uint64_t state = 12345u;
        auto next = [&state]() { return state = state * 6364136223846793005ull + 1442695040888963407ull; };
        for (int i = 0; i < 10000; ++i) {
            test::Bytes bad = fx.blob;
            const int changes = 1 + (int)(next() % 4u);
            for (int k = 0; k < changes; ++k) bad[(next() >> 16) % bad.size()] ^= (uint8_t)(1u + (next() % 255u));
            if (i % 8 == 0) bad.resize((next() >> 16) % bad.size());
            else rehash(bad);
            const ages_result r = fx.api->asset_register(fx.ctx, 2u, bad.data(), bad.size());
            if (r == AGES_OK) CHECK(fx.api->asset_unregister(fx.ctx, 2u) == AGES_OK);
        }
    }
    return test::done("asset_fuzz");
}
