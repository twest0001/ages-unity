// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Component scale other than 1 (the 5.9 LocalSpaceScale model): particles stay in
// unscaled component units, world = local space location + scale * particle, and
// world gravity, wind and motion are divided by the scale, and the air density is
// multiplied by it and pressure divided by it, so drag, lift and pressure do not
// depend on the scale.
#include "tests/cloth_sheet.hpp"

using namespace clt;

namespace {

struct Run {
    std::vector<Vec3> world;
    std::vector<Vec3> solver;
    double strain_mean = 0, strain_worst = 0;
};

// air multiplies the density of still_input; wind is in world units.
Run run(Real scale, Real gravity, bool pinned, bool moving, int count, Vec3 wind = Vec3(0), Real air = 1, Real pressure = 0)
{
    TestHost host;
    Sheet sheet(12, 3);
    if (pinned) {
        sheet.pin(0);
        sheet.pin(11);
    }
    const LodView& lod = sheet.finish();
    ages_cloth_config cfg = default_config();
    cfg.drag = cfg.lift = {0.5f, 0.5f};
    if (air == 0) cfg.drag = cfg.lift = {0.f, 0.f};
    cfg.pressure = {float(pressure), float(pressure)};
    Instance inst{ages::Host(&host.api)};
    CHECK(instance_init(inst, lod, cfg) == AGES_OK);
    StepInput in = still_input();
    in.component_to_world.scale = Vec3(scale);
    in.world_gravity = Vec3(0, 0, gravity);
    in.wind_velocity = wind;
    in.wind_density *= air;
    for (int s = 0; s < count; ++s) {
        if (moving) in.component_to_world.translation = Vec3(Real(s) * scale, Real(s) * Real(0.5) * scale, 0);
        steps(inst, in, 1);
    }
    CHECK(finite_state(inst));
    Run r;
    edge_strain(inst, r.strain_mean, r.strain_worst);
    for (int32_t i = 0; i < inst.particle_count(); ++i) {
        r.solver.push_back(inst.x[uint32_t(i)]);
        r.world.push_back(inst.x[uint32_t(i)] * solver_scale(inst.component_to_world) + inst.local_space_location);
    }
    return r;
}

float worst_difference(const std::vector<Vec3>& a, const std::vector<Vec3>& b)
{
    float worst = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        const float d = (a[i] - b[i]).size();
        if (d > worst) worst = d;
    }
    return worst;
}

}  // namespace

int main()
{
    const Real g = Real(-980.665);

    // Free fall without air: the world acceleration does not depend on the scale.
    {
        const Run one = run(1, g, false, false, 60, Vec3(0), 0);
        const Run two = run(2, g, false, false, 60, Vec3(0), 0);
        const float fall_one = one.world[0].z, fall_two = two.world[0].z;
        printf("free fall: %.2f cm at scale 1, %.2f cm at scale 2\n", double(fall_one), double(fall_two));
        CHECK(fall_one < -300.f);
        CHECK(fabsf(fall_two - fall_one) < 1.e-3f * fabsf(fall_one));
        // The sheet itself is twice as large in the world.
        const float side_one = (one.world[11] - one.world[0]).size(), side_two = (two.world[11] - two.world[0]).size();
        CHECK(fabsf(side_two - 2 * side_one) < 0.01f);
    }

    // A free sheet in a slanted wind (drag and lift) is carried the same world
    // distance at any scale: area and mass both grow with the square of the scale.
    // A few steps only: it also turns, at a rate that does depend on its size.
    {
        const Vec3 wind(300, 0, 800);
        auto drift = [&](Real scale) {
            const Sheet rest(12, 3);   // component units, as in run
            const Run end = run(scale, 0, false, false, 6, wind);
            Vec3 sum(0);
            for (size_t i = 0; i < end.world.size(); ++i) sum += end.world[i] - rest.positions[i] * scale;
            return sum * (Real(1) / Real(end.world.size()));
        };
        const Vec3 one = drift(1), big = drift(Real(2.5));
        printf("wind: sheet drifted %.4f cm at scale 1, %.4f cm at scale 2.5\n", double(one.size()), double(big.size()));
        CHECK(one.size() > 0.5f);
        CHECK((big - one).size() < 0.02f * one.size());
    }

    // A free flat sheet under pressure alone is pushed the same world distance.
    {
        auto drift = [&](Real scale) {
            const Sheet rest(12, 3);
            const Run end = run(scale, 0, false, false, 6, Vec3(0), 0, 5);
            Vec3 sum(0);
            for (size_t i = 0; i < end.world.size(); ++i) sum += end.world[i] - rest.positions[i] * scale;
            return sum * (Real(1) / Real(end.world.size()));
        };
        const Vec3 one = drift(1), big = drift(Real(2.5));
        printf("pressure: sheet drifted %.4f cm at scale 1, %.4f cm at scale 2.5\n", double(one.size()), double(big.size()));
        CHECK(one.size() > 0.5f);
        CHECK((big - one).size() < 0.02f * one.size());
    }

    // A pinned sheet on a moving component at scale 2 is the unit sheet under half
    // gravity and half wind in air twice as dense at half the pressure, mapped by the scale: same
    // particles, same stretch.
    for (bool moving : {false, true}) {
        const Vec3 wind(0, 0, 600);
        const Run half = run(1, g * Real(0.5), true, moving, 180, wind * Real(0.5), 2, 1);
        const Run two = run(2, g, true, moving, 180, wind, 1, 2);
        const float solver = worst_difference(half.solver, two.solver);
        std::vector<Vec3> mapped = half.world;
        for (Vec3& v : mapped) v = v * Real(2);
        const float world = worst_difference(mapped, two.world);
        printf("moving %d: particles differ %.6f, world %.6f cm, stretch %.4f / %.4f\n", int(moving), double(solver),
               double(world), half.strain_worst, two.strain_worst);
        CHECK(solver < 0.01f);
        CHECK(world < 0.02f);
        CHECK(fabs(two.strain_worst - half.strain_worst) < 0.01);
    }

    printf("AGES-PASS ages_cloth_solver_scale\n");
    return 0;
}
