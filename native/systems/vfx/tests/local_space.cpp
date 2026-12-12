// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Particles follow their instance's transform; gravity stays in world space.
#include "vfx_test.hpp"

int main()
{
    ages_vfx_emitter_desc d = test::emitter();
    d.loop_count = 1;  // one burst: 16 steps of 1/16 s end exactly on the loop boundary
    d.velocity_min[0] = d.velocity_max[0] = 3.0f;
    d.gravity[2] = -10.0f;
    test::Plugin p;
    CHECK(p.add_effect(1, test::Effect().add(d, {test::burst(0.0f, 1)}).blob()) == AGES_OK);
    ages_vfx_instance_desc id = test::Plugin::instance_desc(1, 1);
    const float h = float(sqrt(0.5));
    id.transform.rot = {0.0f, 0.0f, h, h};  // 90 degrees about z: local x is world y
    id.transform.pos = {5.0f, 6.0f, 7.0f};
    id.transform.scale = {2.0f, 2.0f, 2.0f};
    const ages_vfx_instance instance = p.spawn(id);
    p.step(0.0625f, 16);

    std::vector<ages_vfx_particle> got = p.particles();
    CHECK(got.size() == 1);
    if (!got.empty()) {
        CHECK_NEAR(got[0].position[0], 5.0, 1e-4);
        CHECK_NEAR(got[0].position[1], 6.0 + 6.0, 1e-4);
        CHECK_NEAR(got[0].position[2], 7.0 - 5.0, 1e-4);
        CHECK_NEAR(got[0].velocity[1], 6.0, 1e-4);
        CHECK_NEAR(got[0].velocity[2], -10.0, 1e-4);
    }

    // Moving the instance moves the particles that already exist.
    ages_vfx_instance_update u = {};
    u.instance = instance;
    u.mask = AGES_VFX_UPDATE_TRANSFORM;
    u.transform = id.transform;
    u.transform.pos.x = 105.0f;
    CHECK(p.vfx->instances_update(p.ctx, p.world, &u, 1) == AGES_OK);
    p.step(0.0f);
    got = p.particles();
    CHECK(got.size() == 1);
    if (!got.empty()) CHECK_NEAR(got[0].position[0], 105.0, 1e-4);
    return test::done("vfx local space");
}
