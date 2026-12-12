// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same physical scene in three host spaces gives the same records.
#include "ml_test.hpp"

using namespace test;

namespace {

void populate(const Fixture& fx)
{
    fx.add({5, 1, 2}, 8.0, AGES_MANYLIGHT_TYPE_SPOT);
    fx.add({-9, 0, 0}, 1.0); // behind the camera
    fx.add({12, -3, 0}, 6.0, AGES_MANYLIGHT_TYPE_RECT);
}

} // namespace

int main()
{
    section("manylight.space_invariance", [] {
        Fixture ref(kYUpLeft); // metres: the reference records
        populate(ref);
        Frame r;
        CHECK(r.build(ref, frame_input(ref.host)) == AGES_OK);
        CHECK(r.out.light_count == 2);

        const SpaceKind kinds[] = {kZUpCm, kYUpLeft, kYUpRight};
        for (const SpaceKind kind : kinds) {
            Fixture fx(kind);
            populate(fx);
            Frame f;
            CHECK(f.build(fx, frame_input(fx.host)) == AGES_OK);
            CHECK(f.out.light_count == r.out.light_count);
            const double unit = 1.0 / double(fx.host.space.meters_per_unit);
            for (uint32_t i = 0; i < f.out.light_count; ++i) {
                const Vec a = fx.host.scene(f.lights[i].position_cr), b = ref.host.scene(r.lights[i].position_cr);
                CHECK_NEAR(a.x, b.x * unit, 1e-3 * unit);
                CHECK_NEAR(a.y, b.y * unit, 1e-3 * unit);
                CHECK_NEAR(a.z, b.z * unit, 1e-3 * unit);
                const Vec da = fx.host.scene(f.lights[i].direction), db = ref.host.scene(r.lights[i].direction);
                CHECK_NEAR(da.z, db.z, 1e-5);
                CHECK_NEAR(f.lights[i].color[0], r.lights[i].color[0] * unit * unit, 1e-3 * unit * unit);
                CHECK_NEAR(f.lights[i].source_radius, r.lights[i].source_radius * unit, 1e-5 * unit);
                CHECK(f.lights[i].flags == r.lights[i].flags);
            }
        }
    });
    return done();
}
