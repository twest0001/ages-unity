// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bad arguments are refused and change nothing.
#include "water_test.hpp"

namespace {

void arguments()
{
    test::Fixture fx;
    const ages_water_waves waves = fx.generated_waves(4);
    const std::vector<ages_water_spline_point> p = fx.square(20);
    const ages_water_body_desc good = fx.body_desc(AGES_WATER_BODY_LAKE, p, waves);
    const ages_water_body lake = fx.add(good);
    const ages_water_floater f = fx.add_pontoons({{0, 0, 0}}, 0.5);
    ages_water_body b = {};

    CHECK(fx.api->body_create(fx.ctx, fx.world, nullptr, &b) != AGES_OK);
    CHECK(fx.api->body_create(fx.ctx, fx.world, &good, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(fx.api->body_create(fx.ctx, ages_water_world(), &good, &b) == AGES_ERR_INVALID_HANDLE);
    ages_water_body_desc d = good;
    d.version = 99;
    CHECK(fx.api->body_create(fx.ctx, fx.world, &d, &b) != AGES_OK);
    d = good;
    d.size = 4;
    CHECK(fx.api->body_create(fx.ctx, fx.world, &d, &b) != AGES_OK);
    d = good;
    d.point_count = 2;
    CHECK(fx.api->body_create(fx.ctx, fx.world, &d, &b) == AGES_ERR_INVALID_ARG);
    d = good;
    d.point_count = AGES_WATER_MAX_SPLINE_POINTS + 1;
    CHECK(fx.api->body_create(fx.ctx, fx.world, &d, &b) == AGES_ERR_INVALID_ARG);
    d = good;
    d.height_offset = NAN;
    CHECK(fx.api->body_set(fx.ctx, fx.world, lake, &d) == AGES_ERR_INVALID_ARG);
    CHECK(b.id == 0);

    CHECK(fx.api->waves_destroy(fx.ctx, waves) != AGES_OK); // a body uses it

    ages_vec3 at = fx.host.pos({0, 0, -1});
    ages_water_sample s = {};
    CHECK(fx.api->query(fx.ctx, fx.world, 0, nullptr, 1, 0, &s) == AGES_ERR_INVALID_ARG);
    CHECK(fx.api->query(fx.ctx, fx.world, NAN, &at, 1, 0, &s) == AGES_ERR_INVALID_ARG);
    CHECK(fx.api->query(fx.ctx, fx.world, 0, &at, 1, 0x80000000u, &s) == AGES_ERR_INVALID_ARG);
    at.x = INFINITY;
    CHECK(fx.api->query(fx.ctx, fx.world, 0, &at, 1, 0, &s) == AGES_ERR_INVALID_ARG);

    ages_water_floater_state state = fx.state(f, {0, 0, 0});
    ages_water_floater_state twice[2] = {state, state};
    ages_water_floater_result r = {};
    CHECK(fx.api->step_range(fx.ctx, fx.world, 0, 1, &r) == AGES_ERR_STATE);
    CHECK(fx.api->step_end(fx.ctx, fx.world) == AGES_ERR_STATE);
    CHECK(fx.api->step_begin(fx.ctx, fx.world, 0, 0.0f, &state, 1) == AGES_ERR_INVALID_ARG);
    CHECK(fx.api->step_begin(fx.ctx, fx.world, 0, 0.02f, twice, 2) == AGES_ERR_INVALID_ARG);
    state.mass_kg = 0;
    CHECK(fx.api->step_begin(fx.ctx, fx.world, 0, 0.02f, &state, 1) == AGES_ERR_INVALID_ARG);
    state = fx.state(f, {0, 0, 0});
    CHECK(fx.api->step_begin(fx.ctx, fx.world, 0, 0.02f, &state, 1) == AGES_OK);
    CHECK(fx.api->step_range(fx.ctx, fx.world, 1, 1, &r) == AGES_ERR_INVALID_ARG);
    CHECK(fx.api->body_destroy(fx.ctx, fx.world, lake) == AGES_ERR_STATE);
    CHECK(fx.api->step_end(fx.ctx, fx.world) == AGES_OK);

    CHECK(fx.api->body_destroy(fx.ctx, fx.world, lake) == AGES_OK);
    CHECK(fx.api->body_destroy(fx.ctx, fx.world, lake) == AGES_ERR_INVALID_HANDLE);
    CHECK(fx.api->waves_destroy(fx.ctx, waves) == AGES_OK);
    CHECK(fx.api->floater_destroy(fx.ctx, fx.world, f) == AGES_OK);
    CHECK(fx.api->floater_destroy(fx.ctx, fx.world, f) == AGES_ERR_INVALID_HANDLE);
    CHECK(fx.api->terrain_unregister(fx.ctx, 12345) != AGES_OK);
}

} // namespace

int main()
{
    test::section("arguments", arguments);
    CHECK(test::g_live == 0);
    return test::done();
}
