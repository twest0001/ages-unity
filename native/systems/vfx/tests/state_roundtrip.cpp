// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Save, load into a fresh plugin, save again: the same bytes, the same handles
// and the same particles from then on.
#include "vfx_test.hpp"

namespace {

std::vector<uint8_t> effect()
{
    ages_vfx_emitter_desc d = test::emitter();
    d.spawn_rate_min = 20.0f;
    d.spawn_rate_max = 40.0f;
    d.lifetime_min = 0.25f;
    d.lifetime_max = 2.0f;
    d.velocity_max[2] = 5.0f;
    ages_vfx_emitter_desc e = test::emitter();
    e.loop_count = 2;
    return test::Effect().add(d).add(e, {test::burst(0.5f, 12)}).blob();
}

}  // namespace

int main()
{
    test::Plugin a;
    CHECK(a.add_effect(5, effect()) == AGES_OK);
    const ages_vfx_instance x = a.spawn(5u, 1);
    const ages_vfx_instance y = a.spawn(5u, 2);
    a.step(0.0625f, 30);
    CHECK(a.vfx->instance_play(a.ctx, a.world, y, AGES_VFX_STOP) == AGES_OK);
    a.step(0.0625f, 3);
    const std::vector<uint8_t> saved = a.save();

    test::Plugin b(0, false);
    CHECK(b.add_effect(5, effect()) == AGES_OK);
    CHECK(b.desc->state_load(b.ctx, saved.data(), saved.size() - 1) != AGES_OK);
    CHECK(b.desc->state_load(b.ctx, saved.data(), saved.size()) == AGES_OK);
    CHECK(b.desc->state_load(b.ctx, saved.data(), saved.size()) == AGES_ERR_STATE);
    CHECK(b.save() == saved);

    b.world = a.world;
    b.frame = a.frame;
    for (int i = 0; i < 20; ++i) {
        a.step(0.0625f);
        b.step(0.0625f);
        CHECK(test::same(a.particles(), b.particles()));
    }
    ages_vfx_instance_info info = {};
    info.size = sizeof(info);
    info.version = AGES_VFX_INSTANCE_INFO_VERSION;
    CHECK(b.vfx->instance_info(b.ctx, b.world, x, &info) == AGES_OK);
    CHECK(info.state == AGES_VFX_STATE_PLAYING);
    return test::done("vfx state roundtrip");
}
