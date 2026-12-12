// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Mutated state and asset blobs with correct checksums: any result, no crash
// and no leak. Run under the sanitizer preset.
#include "wind_test.hpp"

namespace {

uint64_t g_seed = 0x9E3779B97F4A7C15ull;
uint32_t random_below(uint32_t n)
{
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 7;
    g_seed ^= g_seed << 17;
    return uint32_t(g_seed % n);
}

// Flips bytes after `skip` and rewrites the CRC at `crc_at`.
std::vector<uint8_t> mutate(const std::vector<uint8_t>& in, size_t skip, size_t crc_at)
{
    std::vector<uint8_t> out = in;
    const uint32_t edits = 1 + random_below(4);
    for (uint32_t i = 0; i < edits; ++i) {
        const size_t at = skip + random_below(uint32_t(out.size() - skip));
        const uint32_t kind = random_below(3);
        if (kind == 0) out[at] ^= uint8_t(1u << random_below(8));
        else if (kind == 1) out[at] = 0xFF;
        else out[at] = uint8_t(random_below(256));
    }
    const uint32_t crc = ages::crc32(out.data() + skip, out.size() - skip);
    memcpy(out.data() + crc_at, &crc, sizeof(crc));
    return out;
}

}  // namespace

int main()
{
    test::section("state blobs", [] {
        test::Fixture a;
        for (int i = 0; i < 3; ++i) a.add({0, 2.0 * i, 0});
        const ages_wind_force_desc d = a.force(AGES_WIND_FORCE_RADIAL);
        ages_wind_force force = {};
        REQUIRE_OK(a.api->force_create(a.ctx, a.world, &d, &force));
        a.run(5);
        std::vector<uint8_t> blob;
        const ages_writer writer = {&blob, test::vector_write};
        REQUIRE_OK(a.desc->state_save(a.ctx, &writer));
        for (int i = 0; i < 10000; ++i) {
            // ages_state_header: 48 bytes, crc32 at offset 40.
            const std::vector<uint8_t> bad = mutate(blob, sizeof(ages_state_header), 40);
            test::Fixture b(test::kYUpLeft, 8, false);
            if (b.desc->state_load(b.ctx, bad.data(), bad.size()) != AGES_OK) continue;
            ages_wind_update_info info = {};
            info.size = sizeof(info);
            info.version = AGES_WIND_STRUCT_VERSION;
            if (b.api->update_begin(b.ctx, a.world, 0.016f, &info) == AGES_OK && info.bone_count < 100000) {
                std::vector<ages_wind_bone_xform> bones(info.bone_count);
                const ages_view view = {bones.data(), bones.size(), uint32_t(sizeof(ages_wind_bone_xform)), 0};
                b.api->simulate(b.ctx, a.world, 0, info.track_count, &view);
                b.api->update_end(b.ctx, a.world);
            }
        }
    });
    test::section("asset blobs", [] {
        test::Fixture a;
        for (int i = 0; i < 10000; ++i) {
            // AssetHeader: 48 bytes, crc32 at offset 12.
            const std::vector<uint8_t> bad = mutate(a.tree.blob, sizeof(ages::wind::AssetHeader), 12);
            if (a.api->asset_register(a.ctx, 2, bad.data(), bad.size()) != AGES_OK) continue;
            ages_wind_species_desc sd = test::Fixture::species_desc(1);
            sd.asset_id = 2;
            ages_wind_species s = {};
            if (a.api->species_create(a.ctx, a.world, &sd, &s) != AGES_OK) continue;
            const ages_transform t = a.at({0, 0, 0});
            ages_wind_instance instance = {};
            REQUIRE_OK(a.api->instances_create(a.ctx, a.world, s, &t, 1, &instance));
            a.run(3);
            REQUIRE_OK(a.api->species_destroy(a.ctx, a.world, s));
        }
    });
    return test::done();
}
