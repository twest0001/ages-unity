// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Per-particle modules against what they must produce: a hollow cone of
// velocities, a one-roll colour blend and size over life.
#include "vfx_test.hpp"

int main()
{
    ages_vfx_curve ramp;  // 1 at birth to 0 at death, linearly
    for (uint32_t i = 0; i < AGES_VFX_CURVE_SAMPLES; ++i)
        for (int k = 0; k < 4; ++k) ramp.rgba[i * 4 + k] = 1.0f - float(i) / float(AGES_VFX_CURVE_SAMPLES - 1);

    ages_vfx_emitter_desc d = test::emitter();
    d.loop_count = 1;  // one burst: 16 steps of 1/16 s end exactly on the loop boundary
    d.flags = AGES_VFX_EMITTER_CONE_VELOCITY | AGES_VFX_EMITTER_UNIFORM_COLOR;
    d.cone_inner_angle = 0.3f;
    d.cone_angle = 0.6f;
    d.cone_speed_min = d.cone_speed_max = 2.0f;
    d.color_min[1] = d.color_min[2] = 0.0f;  // red
    d.color_max[0] = d.color_max[1] = 0.0f;  // to blue
    d.size_curve = d.mesh_scale_curve = 0;

    test::Effect effect;
    effect.curves.push_back(ramp);
    effect.add(d, {test::burst(0.0f, 200)});
    test::Plugin p;
    CHECK(p.add_effect(1, effect.blob()) == AGES_OK);
    p.spawn(1u);
    p.step(0.0625f, 16);  // age 1 s of 10

    const std::vector<ages_vfx_particle> got = p.particles();
    CHECK(got.size() == 200);
    for (const ages_vfx_particle& q : got) {
        const double speed = hypot(hypot(q.velocity[0], q.velocity[1]), q.velocity[2]);
        CHECK_NEAR(speed, 2.0, 1e-4);
        const double angle = acos(q.velocity[2] / speed);  // the cone's axis is +z
        CHECK(angle >= 0.299 && angle <= 0.601);
        CHECK_NEAR(q.color[0] + q.color[2], 1.0, 1e-5);
        CHECK_NEAR(q.color[1], 0.0, 1e-6);
        for (int i = 0; i < 2; ++i) CHECK_NEAR(q.size[i], 0.9, 1e-5);
        for (int i = 0; i < 3; ++i) CHECK_NEAR(q.mesh_scale[i], 0.9, 1e-5);
    }
    return test::done("vfx modules");
}
