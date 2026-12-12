// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A steady rate: the count and the birth times follow rate x time, whole loops
// carry the fraction of a particle over, and the step size does not matter.
// All times are exact binary fractions.
#include "vfx_test.hpp"

namespace {

std::vector<ages_vfx_particle> run(float rate, float loop, float dt, int steps)
{
    ages_vfx_emitter_desc d = test::emitter();
    d.spawn_rate_min = d.spawn_rate_max = rate;
    d.loop_duration = loop;
    d.velocity_min[0] = d.velocity_max[0] = 100.0f;
    test::Plugin p;
    CHECK(p.add_effect(1, test::Effect().add(d).blob()) == AGES_OK);
    p.spawn(1u);
    p.step(dt, steps);
    return p.particles();
}

void check_rate(const std::vector<ages_vfx_particle>& got, size_t count, double interval, double now)
{
    CHECK(got.size() == count);
    for (size_t i = 0; i < got.size(); ++i) {
        CHECK(got[i].id == i);
        // x = v * age with age = now - i * interval
        CHECK_NEAR(got[i].position[0], 100.0 * (now - double(i) * interval), 1e-3);
    }
}

}  // namespace

int main()
{
    // 8 per second at t = 1.5: ids 0..12.
    check_rate(run(8.0f, 1.0f, 0.0625f, 24), 13, 0.125, 1.5);
    check_rate(run(8.0f, 1.0f, 1.5f, 1), 13, 0.125, 1.5);
    // 4 per second in loops of 0.625 s (2.5 particles each) at t = 1.1875.
    check_rate(run(4.0f, 0.625f, 0.0625f, 19), 5, 0.25, 1.1875);
    return test::done("vfx spawn rate");
}
