// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Capacities: instances, worlds and particles per emitter.
#include "vfx_test.hpp"

int main()
{
    ages_vfx_emitter_desc d = test::emitter();
    d.max_particles = 10;
    test::Plugin p(2);
    CHECK(p.add_effect(1, test::Effect().add(d, {test::burst(0.0f, 100)}).blob()) == AGES_OK);
    const ages_vfx_instance first = p.spawn(1u);
    p.step(0.0625f);
    std::vector<ages_vfx_particle> got = p.particles();
    CHECK(got.size() == 10);
    if (got.size() == 10) CHECK(got[0].id == 90 && got[9].id == 99);  // the oldest are cut

    p.spawn(1u);
    ages_vfx_instance_desc id = test::Plugin::instance_desc(1, 1);
    ages_vfx_instance third = {};
    CHECK(p.vfx->instance_create(p.ctx, p.world, &id, &third) == AGES_VFX_ERR_LIMIT);
    CHECK(p.vfx->instance_destroy(p.ctx, p.world, first) == AGES_OK);
    CHECK(p.vfx->instance_create(p.ctx, p.world, &id, &third) == AGES_OK);

    ages_vfx_world_desc wd = {};
    wd.size = sizeof(wd);
    wd.version = AGES_VFX_WORLD_DESC_VERSION;
    ages_vfx_world w = {};
    for (uint32_t i = 1; i < AGES_VFX_MAX_WORLDS; ++i) CHECK(p.vfx->world_create(p.ctx, &wd, &w) == AGES_OK);
    CHECK(p.vfx->world_create(p.ctx, &wd, &w) == AGES_VFX_ERR_LIMIT);
    return test::done("vfx limits");
}
