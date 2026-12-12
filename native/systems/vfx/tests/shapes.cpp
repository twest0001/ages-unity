// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Every spawn shape, surface and volume, stays on or in its shape.
#include "vfx_test.hpp"

namespace {

std::vector<ages_vfx_particle> spawn(uint32_t type, uint32_t flags, float x, float y, float z)
{
    ages_vfx_emitter_desc d = test::emitter();
    d.shape.type = type;
    d.shape.flags = flags;
    d.shape.size[0] = x;
    d.shape.size[1] = y;
    d.shape.size[2] = z;
    d.shape.offset[0] = 10.0f;
    test::Plugin p;
    CHECK(p.add_effect(1, test::Effect().add(d, {test::burst(0.0f, 1000)}).blob()) == AGES_OK);
    p.spawn(1u);
    p.step(0.0625f);
    std::vector<ages_vfx_particle> got = p.particles();
    CHECK(got.size() == 1000);
    for (ages_vfx_particle& q : got) q.position[0] -= 10.0f;
    return got;
}

}  // namespace

int main()
{
    for (const ages_vfx_particle& q : spawn(AGES_VFX_SHAPE_POINT, 0, 0, 0, 0))
        CHECK(q.position[0] == 0.0f && q.position[1] == 0.0f && q.position[2] == 0.0f);

    for (uint32_t flags : {0u, AGES_VFX_SHAPE_SURFACE_ONLY}) {
        const bool surface = flags != 0;
        for (const ages_vfx_particle& q : spawn(AGES_VFX_SHAPE_SPHERE, flags, 3, 0, 0)) {
            const double r = hypot(hypot(q.position[0], q.position[1]), q.position[2]);
            CHECK(r <= 3.001);
            if (surface) CHECK_NEAR(r, 3.0, 1e-3);
        }
        for (const ages_vfx_particle& q : spawn(AGES_VFX_SHAPE_BOX, flags, 1, 2, 3)) {
            const double u[3] = {fabs(q.position[0]) / 1.0, fabs(q.position[1]) / 2.0, fabs(q.position[2]) / 3.0};
            CHECK(u[0] <= 1.001 && u[1] <= 1.001 && u[2] <= 1.001);
            if (surface) CHECK(u[0] > 0.999 || u[1] > 0.999 || u[2] > 0.999);
        }
        // axis is +z
        for (const ages_vfx_particle& q : spawn(AGES_VFX_SHAPE_CYLINDER, flags, 2, 1, 0)) {
            const double r = hypot(q.position[0], q.position[1]), h = fabs(q.position[2]);
            CHECK(r <= 2.001 && h <= 1.001);
            if (surface) CHECK(r > 1.999 || h > 0.999);
        }
        for (const ages_vfx_particle& q : spawn(AGES_VFX_SHAPE_RING, flags, 4, 3, 0)) {
            const double r = hypot(q.position[0], q.position[1]);
            CHECK_NEAR(q.position[2], 0.0, 1e-4);
            CHECK(r >= 2.999 && r <= 4.001);
            if (surface) CHECK_NEAR(r, 4.0, 1e-3);
        }
    }
    return test::done("vfx shapes");
}
