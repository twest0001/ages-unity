// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Box buoyancy against displaced volume, righting torque and drag.
#include "water_test.hpp"

namespace {

constexpr double kG = 9.8, kDensity = 1000.0;

// A box of the given full size (forward, right, up) metres, in a Y-up host
// where those are host z, x and y.
ages_water_floater add_box(const test::Fixture& fx, double f, double r, double u)
{
    ages_water_shape s = {};
    s.kind = AGES_WATER_SHAPE_BOX;
    s.local.rot = {0, 0, 0, 1};
    s.local.scale = {1, 1, 1};
    s.half_extents = fx.host.pos({f / 2, r / 2, u / 2});
    ages_water_floater_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_WATER_FLOATER_DESC_VERSION;
    d.mode = AGES_WATER_FLOATER_SHAPES;
    d.shape_count = 1;
    d.shapes = &s;
    d.buoyancy = fx.buoyancy();
    ages_water_floater out = {};
    CHECK(fx.api->floater_create(fx.ctx, fx.world, &d, &out) == AGES_OK);
    return out;
}

void displaced_volume()
{
    test::Fixture fx;
    fx.add_lake(50);
    const ages_water_floater box = add_box(fx, 1, 1, 1);
    const double centres[3] = {-2, 0, 2};
    const double volumes[3] = {1, 0.5, 0};
    for (int i = 0; i < 3; ++i) {
        std::vector<ages_water_floater_result> r;
        fx.step({fx.state(box, {0, 0, centres[i]})}, r);
        CHECK_NEAR(fx.host.scene(r[0].force.x, r[0].force.y, r[0].force.z).z, volumes[i] * kDensity * kG, 20);
        CHECK_NEAR(r[0].submerged_fraction, volumes[i], 1e-3);
    }
}

void righting_torque()
{
    test::Fixture fx;
    fx.add_lake(50);
    // Beam 4, draught 0.25: metacentric height far above the centre of mass.
    const ages_water_floater box = add_box(fx, 1, 4, 0.5);
    const ages_vec3 axis = fx.host.dir({1, 0, 0});
    for (double angle : {0.1, -0.1}) {
        ages_water_floater_state s = fx.state(box, {0, 0, 0});
        const float h = float(sin(angle / 2));
        s.rotation = {axis.x * h, axis.y * h, axis.z * h, float(cos(angle / 2))};
        std::vector<ages_water_floater_result> r;
        fx.step({s}, r);
        const double about = r[0].torque.x * axis.x + r[0].torque.y * axis.y + r[0].torque.z * axis.z;
        CHECK(about * angle < 0);
    }
}

void drag_opposes_and_never_reverses()
{
    test::Fixture fx;
    fx.add_lake(50);
    const ages_water_floater box = add_box(fx, 1, 1, 1);
    const float dt = 1.0f / 60.0f;
    for (double speed : {2.0, 500.0}) {
        const double mass = 10;
        ages_water_floater_state s = fx.state(box, {0, 0, -2}, mass);
        s.linear_velocity = fx.host.pos({speed, 0, 0});
        std::vector<ages_water_floater_result> r;
        fx.step({s}, r, 0, dt);
        const double along = fx.host.scene(r[0].force.x, r[0].force.y, r[0].force.z).x +
                             fx.host.scene(r[0].accel.x, r[0].accel.y, r[0].accel.z).x * mass;
        CHECK(along < 0);
        CHECK(speed + along / mass * double(dt) >= -1e-3);
    }
}

} // namespace

int main()
{
    test::section("displaced volume", displaced_volume);
    test::section("righting torque", righting_torque);
    test::section("drag", drag_opposes_and_never_reverses);
    CHECK(test::g_live == 0);
    return test::done();
}
