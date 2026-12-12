// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One physical scene in three host spaces gives one physical answer.
#include "water_test.hpp"

using test::Vec;

namespace {

struct Out {
    double immersion[6];
    Vec normal[6], force[2], torque[2];
};

Out run(test::SpaceKind kind)
{
    test::Fixture fx(kind);
    const double u = 1.0 / double(fx.host.space.meters_per_unit);
    // Basis determinant: pseudovectors flip in a mirrored scene.
    const Vec f = {1, 0, 0}, r = {0, 1, 0};
    const ages_vec3 hf = fx.host.dir(f), hr = fx.host.dir(r), hu = fx.host.dir({0, 0, 1});
    const double det = hf.x * (hr.y * hu.z - hr.z * hu.y) - hf.y * (hr.x * hu.z - hr.z * hu.x) +
                       hf.z * (hr.x * hu.y - hr.y * hu.x);
    fx.add_lake(40, fx.generated_waves());
    Out out = {};
    for (int i = 0; i < 6; ++i) {
        const ages_water_sample s = fx.query({i * 3.1 - 8, i * 1.3 - 2, -1}, i * 0.8, AGES_WATER_QUERY_WAVES);
        out.immersion[i] = s.immersion / u;
        out.normal[i] = fx.host.scene(s.normal.x, s.normal.y, s.normal.z);
    }
    const ages_water_floater body = fx.add_pontoons({{-1, -0.5, 0}, {1, -0.5, 0}, {0, 0.7, 0}}, 0.6);
    for (int i = 0; i < 2; ++i) {
        std::vector<ages_water_floater_result> res;
        ages_water_floater_state s = fx.state(body, {i * 5.0, 2, -0.2 * i});
        s.linear_velocity = fx.host.pos({1, 0.5, 0.3});
        fx.step({s}, res, 1.5 + i);
        const Vec force = fx.host.scene(res[0].force.x, res[0].force.y, res[0].force.z);
        const Vec torque = fx.host.scene(res[0].torque.x, res[0].torque.y, res[0].torque.z);
        out.force[i] = {force.x / u, force.y / u, force.z / u};
        out.torque[i] = {det * torque.x / (u * u), det * torque.y / (u * u), det * torque.z / (u * u)};
    }
    return out;
}

void same()
{
    const Out a = run(test::kYUpLeft);
    for (int kind : {int(test::kZUpCm), int(test::kYUpRight)}) {
        const Out b = run(test::SpaceKind(kind));
        for (int i = 0; i < 6; ++i) {
            CHECK_NEAR(b.immersion[i], a.immersion[i], 2e-3);
            CHECK_NEAR(b.normal[i].x, a.normal[i].x, 2e-3);
            CHECK_NEAR(b.normal[i].y, a.normal[i].y, 2e-3);
            CHECK_NEAR(b.normal[i].z, a.normal[i].z, 2e-3);
        }
        for (int i = 0; i < 2; ++i) {
            CHECK_NEAR(b.force[i].x, a.force[i].x, 1);
            CHECK_NEAR(b.force[i].y, a.force[i].y, 1);
            CHECK_NEAR(b.force[i].z, a.force[i].z, 1);
            CHECK_NEAR(b.torque[i].x, a.torque[i].x, 2);
            CHECK_NEAR(b.torque[i].y, a.torque[i].y, 2);
            CHECK_NEAR(b.torque[i].z, a.torque[i].z, 2);
        }
    }
}

} // namespace

int main()
{
    test::section("three spaces", same);
    CHECK(test::g_live == 0);
    return test::done();
}
