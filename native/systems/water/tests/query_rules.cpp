// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Which body covers a point, its surface, depth and flow, per body type.
#include "water_test.hpp"

using test::Vec;

namespace {

constexpr uint32_t kIn = AGES_WATER_SAMPLE_HAS_BODY | AGES_WATER_SAMPLE_IN_WATER;

void lake()
{
    test::Fixture fx;
    const ages_water_body lake = fx.add_lake(20);
    ages_water_sample s = fx.query({0, 0, -1});
    CHECK(s.flags == kIn && s.body.id == lake.id);
    // Surface at 0, point at -1: immersion 1. No terrain: the spline's depth.
    CHECK_NEAR(s.immersion, 1.0, 1e-5);
    CHECK_NEAR(s.plane_height, 0.0, 1e-5);
    CHECK_NEAR(s.depth, 5.0, 1e-5);
    s = fx.query({0, 0, 2});
    CHECK(s.flags == AGES_WATER_SAMPLE_HAS_BODY);
    CHECK_NEAR(s.immersion, -2.0, 1e-5);
    CHECK(fx.query({25, 0, 0}).flags == 0);
}

void lake_fallback_depth()
{
    test::Fixture fx;
    fx.add_lake(20, {}, 0, 0); // no depth on the spline
    CHECK_NEAR(fx.query({0, 0, -1}).depth, 5.12, 1e-5);
}

void island()
{
    test::Fixture fx;
    const std::vector<ages_water_spline_point> p = fx.square(20);
    ages_vec3 outline[4] = {fx.host.pos({-5, -5, 0}), fx.host.pos({-5, 5, 0}), fx.host.pos({5, 5, 0}),
                            fx.host.pos({5, -5, 0})};
    ages_water_island is = {};
    is.points = outline;
    is.count = 4;
    ages_water_body_desc d = fx.body_desc(AGES_WATER_BODY_LAKE, p);
    d.islands = &is;
    d.island_count = 1;
    fx.add(d);
    CHECK(fx.query({0, 0, -1}).flags == 0);
    CHECK(fx.query({10, 0, -1}).flags == kIn);
}

void terrain_depth()
{
    test::Fixture fx;
    const float h = fx.host.len(-3);
    const float heights[4] = {h, h, h, h};
    ages_water_terrain_desc t = {};
    t.size = sizeof(t);
    t.version = AGES_WATER_TERRAIN_DESC_VERSION;
    t.columns = t.rows = 2;
    t.origin = fx.host.pos({-30, -30, 0});
    t.spacing = fx.host.len(60);
    t.heights = heights;
    CHECK(fx.api->terrain_register(fx.ctx, 7, &t) == AGES_OK);
    const std::vector<ages_water_spline_point> p = fx.square(20);
    ages_water_body_desc d = fx.body_desc(AGES_WATER_BODY_LAKE, p);
    d.terrain_id = 7;
    fx.add(d);
    // Surface 0 over ground -3.
    CHECK_NEAR(fx.query({0, 0, -1}).depth, 3.0, 1e-5);
}

void exclusion()
{
    test::Fixture fx;
    fx.add_lake(20);
    ages_water_exclusion e = {};
    e.center = fx.host.pos({0, 0, -1});
    e.rotation = {0, 0, 0, 1};
    e.half_extents = {fx.host.len(2), fx.host.len(2), fx.host.len(2)};
    CHECK(fx.api->exclusion_set(fx.ctx, fx.world, &e, 1) == AGES_OK);
    ages_water_sample s = fx.query({0, 0, -1});
    CHECK(s.flags == (AGES_WATER_SAMPLE_HAS_BODY | AGES_WATER_SAMPLE_EXCLUDED));
    CHECK_NEAR(s.immersion, 0.0, 1e-5);
    s = fx.query({0, 0, -1}, 0, AGES_WATER_QUERY_IGNORE_EXCLUSIONS);
    CHECK_NEAR(s.immersion, 1.0, 1e-5);
}

void river()
{
    test::Fixture fx;
    // Straight along forward, 40 m: width 10, depth 2 to 4, 3 m/s.
    const std::vector<ages_water_spline_point> p = {fx.spline_point({0, 0, 0}, 10, 2, 3),
                                                    fx.spline_point({40, 0, 0}, 10, 4, 3)};
    fx.add(fx.body_desc(AGES_WATER_BODY_RIVER, p, {}, AGES_WATER_BODY_AUTO_TANGENTS));
    const ages_water_sample s = fx.query({10, 0, -1});
    CHECK(s.flags == kIn);
    CHECK_NEAR(s.immersion, 1.0, 1e-4);
    CHECK_NEAR(s.depth, 2.5, 1e-3); // a quarter of the way from 2 to 4
    const Vec flow = fx.host.scene(s.velocity.x, s.velocity.y, s.velocity.z);
    CHECK_NEAR(flow.x, 3.0, 1e-4);
    CHECK_NEAR(flow.y, 0.0, 1e-4);
    CHECK(fx.query({10, 6, -1}).flags == 0); // half width 5
}

void ocean()
{
    test::Fixture fx;
    const std::vector<ages_water_spline_point> land = fx.square(10);
    fx.add(fx.body_desc(AGES_WATER_BODY_OCEAN, land));
    CHECK(fx.query({0, 0, -1}).flags == 0);
    const ages_water_sample s = fx.query({30, 0, -1});
    CHECK(s.flags == kIn);
    CHECK_NEAR(s.depth, 30.0, 1e-4); // the fallback with no terrain
}

void overlap()
{
    test::Fixture fx;
    const ages_water_body low = fx.add_lake(20, {}, 0);
    const ages_water_body high = fx.add_lake(10, {}, 1);
    // The greatest immersion wins: 2 against 1.
    ages_water_sample s = fx.query({0, 0, -1});
    CHECK(s.body.id == high.id);
    CHECK_NEAR(s.immersion, 2.0, 1e-5);
    CHECK(fx.query({15, 0, -1}).body.id == low.id);
}

} // namespace

int main()
{
    test::section("lake", lake);
    test::section("lake with no depth on the spline", lake_fallback_depth);
    test::section("island", island);
    test::section("terrain depth", terrain_depth);
    test::section("exclusion box", exclusion);
    test::section("river", river);
    test::section("ocean", ocean);
    test::section("overlapping bodies", overlap);
    CHECK(test::g_live == 0);
    return test::done();
}
