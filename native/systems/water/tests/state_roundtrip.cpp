// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Save, load into a fresh plugin, register the assets again: the same handles,
// the same bytes and the same results.
#include "water_test.hpp"

namespace {

void register_terrain(const test::Fixture& fx)
{
    const float h = fx.host.len(-4);
    const float heights[4] = {h, h, h, h};
    ages_water_terrain_desc t = {};
    t.size = sizeof(t);
    t.version = AGES_WATER_TERRAIN_DESC_VERSION;
    t.columns = t.rows = 2;
    t.origin = fx.host.pos({-100, -100, 0});
    t.spacing = fx.host.len(200);
    t.heights = heights;
    CHECK(fx.api->terrain_register(fx.ctx, 1, &t) == AGES_OK);
}

void roundtrip()
{
    for (int kind = 0; kind < 3; ++kind) {
        test::Fixture a{test::SpaceKind(kind)};
        register_terrain(a);
        const std::vector<ages_water_spline_point> p = a.square(40);
        ages_water_body_desc d = a.body_desc(AGES_WATER_BODY_LAKE, p, a.generated_waves());
        d.terrain_id = 1;
        const ages_water_body lake = a.add(d);
        const ages_water_floater f = a.add_pontoons({{-1, 0, 0}, {1, 0, 0}}, 0.5);
        std::vector<ages_water_floater_result> ra, rb;
        a.step({a.state(f, {0, 0, 0})}, ra, 1.0);

        const test::Bytes saved = test::save_state(a.desc, a.ctx);
        test::Fixture b{test::SpaceKind(kind), false};
        CHECK(b.desc->state_load(b.ctx, saved.data(), saved.size() - 1) != AGES_OK);
        CHECK(b.desc->state_load(b.ctx, saved.data(), saved.size()) == AGES_OK);
        b.world = a.world;
        CHECK(test::save_state(b.desc, b.ctx) == saved);
        register_terrain(b);

        for (double t = 0; t < 5; t += 0.7) {
            const ages_water_sample x = a.query({3, 2, -1}, t, AGES_WATER_QUERY_WAVES);
            const ages_water_sample y = b.query({3, 2, -1}, t, AGES_WATER_QUERY_WAVES);
            CHECK(x.body.id == lake.id && memcmp(&x, &y, sizeof(x)) == 0);
            a.step({a.state(f, {0, 0, 0})}, ra, t);
            b.step({b.state(f, {0, 0, 0})}, rb, t);
            CHECK(memcmp(ra.data(), rb.data(), sizeof(ra[0])) == 0);
        }
        // A loaded context refuses a second load.
        CHECK(b.desc->state_load(b.ctx, saved.data(), saved.size()) == AGES_ERR_STATE);
    }
}

void empty()
{
    test::Fixture a(test::kYUpLeft, false), b(test::kYUpLeft, false);
    const test::Bytes saved = test::save_state(a.desc, a.ctx);
    CHECK(b.desc->state_load(b.ctx, saved.data(), saved.size()) == AGES_OK);
    CHECK(test::save_state(b.desc, b.ctx) == saved);
}

} // namespace

int main()
{
    test::section("state roundtrip in three spaces", roundtrip);
    test::section("state roundtrip with nothing alive", empty);
    CHECK(test::g_live == 0);
    return test::done();
}
