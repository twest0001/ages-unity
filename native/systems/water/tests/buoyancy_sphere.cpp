// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Pontoon forces against the volume of a cut sphere, and a box coming to rest.
#include "water_test.hpp"

namespace {

constexpr double kRadius = 1.0, kCoefficient = 1000.0; // m, N per m^3 (defaults)

double cap_volume(double h) { return M_PI * h * h * (3 * kRadius - h) / 3; }

void cap_force()
{
    test::Fixture fx;
    fx.add_lake(50);
    const ages_water_floater f = fx.add_pontoons({{0, 0, 0}}, kRadius);
    // h = water level - pontoon bottom, so the centre is at radius - h.
    for (double h : {0.0, 0.5, 1.0, 2.0, 3.0}) {
        std::vector<ages_water_floater_result> r;
        fx.step({fx.state(f, {0, 0, kRadius - h})}, r);
        const double clamped = h < 2 * kRadius ? h : 2 * kRadius;
        const test::Vec force = fx.host.scene(r[0].force.x, r[0].force.y, r[0].force.z);
        CHECK_NEAR(force.z, cap_volume(clamped) * kCoefficient, 0.05);
        CHECK_NEAR(force.x, 0, 1e-3);
        CHECK_NEAR(r[0].submerged_fraction, cap_volume(clamped) / cap_volume(2 * kRadius), 1e-5);
    }
}

void settles()
{
    test::Fixture fx;
    fx.add_lake(50);
    // Four equal weights of 1/4: the total is one pontoon's force. Half
    // submerged (h = r) gives 2 pi / 3 * 1000 = 2094.4 N, so 213.7 kg rests
    // with its pontoon centres on the surface.
    const double mass = cap_volume(kRadius) * kCoefficient / 9.8;
    const ages_water_floater f = fx.add_pontoons({{-2, -2, 0}, {-2, 2, 0}, {2, 2, 0}, {2, -2, 0}}, kRadius);
    double z = 0.6, v = 0;
    const float dt = 1.0f / 60.0f;
    for (int i = 0; i < 1800; ++i) { // 30 s
        ages_water_floater_state s = fx.state(f, {0, 0, z}, mass);
        s.linear_velocity = fx.host.pos({0, 0, v});
        std::vector<ages_water_floater_result> r;
        fx.step({s}, r, i * double(dt), dt);
        const double up = fx.host.scene(r[0].force.x, r[0].force.y, r[0].force.z).z;
        v += (up / mass - 9.8) * dt;
        z += v * dt;
    }
    CHECK_NEAR(z, 0, 0.01);
    CHECK_NEAR(v, 0, 0.01);
}

void entered_and_exited()
{
    test::Fixture fx;
    fx.add_lake(50);
    const ages_water_floater f = fx.add_pontoons({{0, 0, 0}}, kRadius);
    std::vector<ages_water_floater_result> r;
    fx.step({fx.state(f, {0, 0, 5})}, r);
    CHECK(r[0].entered_mask == 0 && r[0].in_water_mask == 0);
    fx.step({fx.state(f, {0, 0, 0})}, r);
    CHECK(r[0].entered_mask == 1 && r[0].in_water_mask == 1 && r[0].exited_mask == 0);
    fx.step({fx.state(f, {0, 0, 0})}, r);
    CHECK(r[0].entered_mask == 0);
    fx.step({fx.state(f, {0, 0, 5})}, r);
    CHECK(r[0].exited_mask == 1 && r[0].flags == 0);
}

} // namespace

int main()
{
    test::section("cap volume", cap_force);
    test::section("a box settles where Archimedes says", settles);
    test::section("entered and exited", entered_and_exited);
    CHECK(test::g_live == 0);
    return test::done();
}
