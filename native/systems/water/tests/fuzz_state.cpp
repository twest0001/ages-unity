// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Damaged state blobs are refused or loaded, never crashed on.
#include "water_test.hpp"

namespace {

using test::Bytes;

void reseal(Bytes& blob)
{
    if (blob.size() < sizeof(ages_state_header)) return;
    ages_state_header h;
    memcpy(&h, blob.data(), sizeof(h));
    h.total_size = blob.size();
    h.crc32 = ages::crc32(blob.data() + sizeof(h), blob.size() - sizeof(h));
    memcpy(blob.data(), &h, sizeof(h));
}

// Something of every saved kind.
void fill(const test::Fixture& fx)
{
    const std::vector<ages_water_spline_point> p = fx.square(40);
    ages_water_body_desc d = fx.body_desc(AGES_WATER_BODY_LAKE, p, fx.generated_waves());
    ages_vec3 outline[3] = {fx.host.pos({0, 0, 0}), fx.host.pos({4, 0, 0}), fx.host.pos({0, 4, 0})};
    ages_water_island island = {};
    island.points = outline;
    island.count = 3;
    d.islands = &island;
    d.island_count = 1;
    fx.add(d);
    const std::vector<ages_water_spline_point> river = {fx.spline_point({50, 0, 0}, 6, 2, 1),
                                                        fx.spline_point({80, 5, 0}, 6, 2, 1)};
    fx.add(fx.body_desc(AGES_WATER_BODY_RIVER, river, {}, AGES_WATER_BODY_AUTO_TANGENTS));
    ages_water_exclusion e = {};
    e.rotation = {0, 0, 0, 1};
    e.half_extents = {1, 1, 1};
    CHECK(fx.api->exclusion_set(fx.ctx, fx.world, &e, 1) == AGES_OK);
    fx.add_pontoons({{-1, 0, 0}, {1, 0, 0}}, 0.5);
    ages_water_surface_desc sd = {};
    sd.size = sizeof(sd);
    sd.version = AGES_WATER_SURFACE_DESC_VERSION;
    sd.half_extent_forward = sd.half_extent_right = fx.host.len(96);
    sd.tile_size = fx.host.len(24);
    sd.lod_count = 3;
    sd.lod_scale = fx.host.len(48);
    CHECK(fx.api->surface_build(fx.ctx, fx.world, &sd) == AGES_OK);
}

void mutations()
{
    test::Fixture fx;
    fill(fx);
    const Bytes good = test::save_state(fx.desc, fx.ctx);
    test::Random rng(7);
    for (int i = 0; i < 6000; ++i) {
        Bytes blob = good;
        const uint32_t edits = 1 + rng.below(8);
        for (uint32_t k = 0; k < edits; ++k) {
            const uint32_t at = rng.below(uint32_t(blob.size()));
            switch (rng.below(3)) {
            case 0: blob[at] ^= uint8_t(1u << rng.below(8)); break;
            case 1: blob[at] = uint8_t(rng.u64()); break;
            default:
                // A whole word of ones: huge counts.
                for (uint32_t b = 0; b < 4 && at + b < blob.size(); ++b) blob[at + b] = 0xFF;
            }
        }
        if (rng.below(10) == 0) blob.resize(rng.below(uint32_t(blob.size())) + 1);
        if (rng.below(4)) reseal(blob); // most get past the checksum
        test::Fixture other(test::kYUpLeft, false);
        if (other.desc->state_load(other.ctx, blob.data(), blob.size()) == AGES_OK) {
            other.world = fx.world;
            const ages_vec3 at = {0, -1, 0};
            ages_water_sample s = {};
            const ages_result r = other.api->query(other.ctx, other.world, 1.0, &at, 1, AGES_WATER_QUERY_WAVES, &s);
            CHECK(r == AGES_OK || r == AGES_ERR_INVALID_HANDLE);
        }
    }
}

} // namespace

int main()
{
    test::section("mutated state", mutations);
    CHECK(test::g_live == 0);
    return test::done();
}
