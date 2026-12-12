// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same inputs give the same bytes, however the slots are split; another
// seed gives other particles.
#include "vfx_test.hpp"

namespace {

std::vector<ages_vfx_particle> run(uint32_t seed, uint32_t chunk)
{
    ages_vfx_emitter_desc d = test::emitter();
    d.spawn_rate_min = 100.0f;
    d.spawn_rate_max = 300.0f;
    d.spawn_probability = 0.75f;
    d.lifetime_min = 0.5f;
    d.lifetime_max = 1.5f;
    d.shape.type = AGES_VFX_SHAPE_SPHERE;
    d.shape.size[0] = 2.0f;
    d.flags = AGES_VFX_EMITTER_CONE_VELOCITY;
    d.cone_angle = 1.0f;
    d.cone_speed_min = 1.0f;
    d.cone_speed_max = 5.0f;
    d.gravity[2] = -9.0f;
    test::Plugin p;
    CHECK(p.add_effect(1, test::Effect().add(d, {test::burst(0.5f, 64)}).blob()) == AGES_OK);
    p.spawn(1u, seed);
    p.step(0.03125f, 100);
    return p.particles(chunk);
}

}  // namespace

int main()
{
    const std::vector<ages_vfx_particle> a = run(7, 1u << 20);
    CHECK(!a.empty());
    CHECK(test::same(a, run(7, 1u << 20)));
    CHECK(test::same(a, run(7, 17)));
    CHECK(!test::same(a, run(8, 1u << 20)));
    return test::done("vfx determinism");
}
