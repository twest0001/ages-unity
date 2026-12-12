// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A state from an incompatible build is refused; the receiving context stays
// empty and usable and the running one is untouched.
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

Bytes with_header(Bytes blob, uint32_t schema, const char* system)
{
    ages_state_header h;
    memcpy(&h, blob.data(), sizeof(h));
    h.schema = schema;
    memset(h.system, 0, sizeof(h.system));
    memcpy(h.system, system, strlen(system));
    memcpy(blob.data(), &h, sizeof(h));
    reseal(blob);
    return blob;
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

void incompatible()
{
    test::Fixture fx;
    fill(fx);
    const Bytes good = test::save_state(fx.desc, fx.ctx);
    const Bytes bad[4] = {with_header(good, AGES_WATER_STATE_SCHEMA + 1, "water"), with_header(good, 0, "water"),
                          with_header(good, AGES_WATER_STATE_SCHEMA, "sky"), Bytes(64, 0xAB)};
    for (const Bytes& blob : bad) {
        test::Fixture other(test::kYUpLeft, false);
        CHECK(other.desc->state_load(other.ctx, blob.data(), blob.size()) != AGES_OK);
        // Still empty: the good one loads.
        CHECK(other.desc->state_load(other.ctx, good.data(), good.size()) == AGES_OK);
    }
    CHECK(test::save_state(fx.desc, fx.ctx) == good);
}

} // namespace

int main()
{
    test::section("incompatible state", incompatible);
    CHECK(test::g_live == 0);
    return test::done();
}
