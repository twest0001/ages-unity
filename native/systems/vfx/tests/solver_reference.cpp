// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The force solve against its closed form, without and with drag and wind.
#include "vfx_test.hpp"

namespace {

ages_vfx_particle one(const ages_vfx_emitter_desc& d, float wind_x)
{
    test::Plugin p;
    CHECK(p.add_effect(1, test::Effect().add(d, {test::burst(0.0f, 1)}).blob()) == AGES_OK);
    ages_vfx_instance_desc id = test::Plugin::instance_desc(1, 1);
    id.wind[0] = wind_x;
    p.spawn(id);
    p.step(0.0625f, 16);  // age 1 s
    const std::vector<ages_vfx_particle> got = p.particles();
    CHECK(got.size() == 1);
    return got.empty() ? ages_vfx_particle{} : got[0];
}

}  // namespace

int main()
{
    const double v[3] = {1.0, 2.0, 3.0}, g[3] = {0.0, 0.0, -10.0};
    ages_vfx_emitter_desc d = test::emitter();
    d.loop_count = 1;
    for (int i = 0; i < 3; ++i) {
        d.velocity_min[i] = d.velocity_max[i] = float(v[i]);
        d.gravity[i] = float(g[i]);
    }

    ages_vfx_particle p = one(d, 0.0f);
    for (int i = 0; i < 3; ++i) {
        CHECK_NEAR(p.position[i], v[i] + 0.5 * g[i], 1e-4);
        CHECK_NEAR(p.velocity[i], v[i] + g[i], 1e-4);
    }
    CHECK_NEAR(p.lifetime, 10.0, 1e-6);
    CHECK_NEAR(p.normalized_age, 0.1, 1e-6);

    // drag 2/s, wind 0.5 along x; a force of 4 on a mass of 2 is 2 units/s^2.
    d.drag_min = d.drag_max = 2.0f;
    d.wind_scale = 1.0f;
    d.mass_min = d.mass_max = 2.0f;
    d.acceleration_min[0] = d.acceleration_max[0] = 4.0f;
    p = one(d, 0.5f);
    const double k = 2.0, wind[3] = {0.5, 0.0, 0.0}, a[3] = {2.0, 0.0, -10.0};
    const double decay = exp(-k);
    for (int i = 0; i < 3; ++i) {
        const double terminal = a[i] / k + wind[i];
        CHECK_NEAR(p.position[i], (v[i] - terminal) * (1.0 - decay) / k + terminal, 1e-4);
        CHECK_NEAR(p.velocity[i], (v[i] - terminal) * decay + terminal, 1e-4);
    }
    return test::done("vfx solver reference");
}
