// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The pose itself: calm air, wind strength, forward kinematics, extreme time
// steps and a host with other axes and units.
#include "wind_test.hpp"

namespace {

double mean_displacement(float speed)
{
    test::Fixture fx;
    const ages_wind_instance instance = fx.add({0, 0, 0});
    fx.set_wind(speed);
    fx.run(120);
    double total = 0;
    for (int i = 0; i < 600; ++i) {
        fx.step();
        total += fx.displacement(fx.offset(instance));
    }
    return total / 600;
}

bool sane(const test::Fixture& fx)
{
    for (const ages_wind_bone_xform& x : fx.bones) {
        const double n = double(x.rot.x) * x.rot.x + double(x.rot.y) * x.rot.y + double(x.rot.z) * x.rot.z +
                         double(x.rot.w) * x.rot.w;
        if (!(fabs(n - 1.0) < 1e-3) || !(fabs(x.trans.x) < 1e4f && fabs(x.trans.y) < 1e4f && fabs(x.trans.z) < 1e4f))
            return false;
    }
    return true;
}

}  // namespace

int main()
{
    test::section("calm air leaves the rest pose", [] {
        test::Fixture fx;
        const ages_wind_instance instance = fx.add({0, 0, 0});
        fx.set_wind(0);
        fx.run(900);
        CHECK(fx.displacement(fx.offset(instance)) < 0.01);
    });
    test::section("stronger wind bends further", [] {
        const double light = mean_displacement(4), strong = mean_displacement(10);
        CHECK(light > 0.001);
        CHECK(strong > 1.5 * light);
    });
    test::section("children keep their offset in the parent's frame", [] {
        test::Fixture fx;
        const ages_wind_instance instance = fx.add({0, 0, 0});
        fx.set_wind(12, {0, 1, 0});
        fx.run(120);
        const uint32_t first = fx.offset(instance);
        for (uint32_t i = 1; i < fx.tree.count(); ++i) {
            const uint32_t parent = uint32_t(fx.tree.parent[i]);
            const test::Vec a = fx.posed(first, i), b = fx.posed(first, parent);
            const test::Vec c = fx.tree.bind[i], d = fx.tree.bind[parent];
            const double posed = sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
            const double rest = sqrt((c.x - d.x) * (c.x - d.x) + (c.y - d.y) * (c.y - d.y) + (c.z - d.z) * (c.z - d.z));
            CHECK_NEAR(posed, rest, 1e-4);
        }
    });
    test::section("stable at 10 and 240 frames per second in a gale", [] {
        const float steps[2] = {0.1f, 1.0f / 240.0f};
        for (float dt : steps) {
            test::Fixture fx;
            fx.add({0, 0, 0});
            fx.set_wind(40);
            for (int i = 0; i < 600; ++i) {
                fx.step(dt);
                CHECK(sane(fx));
            }
        }
    });
    test::section("a Z-up centimetre host moves the same in scene terms", [] {
        test::Fixture a(test::kYUpLeft), b(test::kZUpCm);
        const ages_wind_instance ia = a.add({0, 0, 0}), ib = b.add({0, 0, 0});
        a.set_wind(8, {1, 0.5, 0});
        b.set_wind(8, {1, 0.5, 0});
        for (int frame = 0; frame < 300; ++frame) {
            a.step();
            b.step();
        }
        for (uint32_t i = 0; i < a.tree.count(); ++i) {
            const test::Vec p = a.posed(a.offset(ia), i), q = b.posed(b.offset(ib), i);
            CHECK_NEAR(p.x, q.x, 2e-3);
            CHECK_NEAR(p.y, q.y, 2e-3);
            CHECK_NEAR(p.z, q.z, 2e-3);
        }
    });
    test::section("any split of simulate gives the same bytes", [] {
        test::Fixture a, b;
        a.add({0, 0, 0});
        b.add({0, 0, 0});
        const ages_wind_force_desc d = a.force(AGES_WIND_FORCE_SWIRL);
        ages_wind_force f = {};
        REQUIRE_OK(a.api->force_create(a.ctx, a.world, &d, &f));
        REQUIRE_OK(b.api->force_create(b.ctx, b.world, &d, &f));
        for (int frame = 0; frame < 120; ++frame) {
            a.step();
            b.step(1.0f / 60.0f, 3);
            CHECK(a.bones.size() == b.bones.size() &&
                  memcmp(a.bones.data(), b.bones.data(), a.bones.size() * sizeof(ages_wind_bone_xform)) == 0);
        }
    });
    return test::done();
}
