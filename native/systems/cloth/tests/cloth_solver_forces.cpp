// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Pressure, wind drag, terminal fall speed, outer drag on back faces and the two
// dampings against their closed forms (A-solver.md line 3). Gravity override and
// scale are applied by the ABI glue and need a cooked asset, so they are not here.
#include <math.h>

#include "tests/cloth_sheet.hpp"

using namespace clt;

namespace {

constexpr double kArea = 50;        // cm^2
constexpr double kMass = 0.001;     // kg per particle
constexpr double kDensity = 1.225e-6;
// The 5.9 time-step smoothing starts at 1/30 s, so one step at 1/30 s uses exactly that.
constexpr double kDt = 1.0 / 30.0;

// One dynamic triangle with its normal along +Z; vertex 3 is pinned and unused.
void make_triangle(Sheet& sheet)
{
    sheet.pin(3);
    sheet.tris = {Tri{{0, 1, 2}}};
    sheet.crossing.clear();
    sheet.bending.clear();
}

ages_cloth_config quiet_config()
{
    ages_cloth_config c = default_config();
    c.damping_coefficient = 0;
    c.drag = {0, 0};
    c.lift = {0, 0};
    c.pressure = {0, 0};
    return c;
}

StepInput quiet_input()
{
    StepInput in = still_input();
    in.delta_time = Real(kDt);
    in.world_gravity = Vec3(0, 0, 0);
    return in;
}

bool close(double got, double want, double relative) { return fabs(got - want) <= relative * fabs(want); }

// The velocity of the first dynamic particle after one step from rest.
Vec3 one_step_velocity(const ages_cloth_config& cfg, const StepInput& in)
{
    TestHost host;
    Sheet sheet(2, 10);
    make_triangle(sheet);
    const LodView& lod = sheet.finish();
    Instance inst{ages::Host(&host.api)};
    CHECK(instance_init(inst, lod, cfg) == AGES_OK);
    steps(inst, in, 1);
    return inst.v[0];
}

}  // namespace

int main()
{
    {   // pressure pushes along the face normal with A p / 100 per vertex
        ages_cloth_config cfg = quiet_config();
        cfg.pressure = {100, 100};
        const Vec3 v = one_step_velocity(cfg, quiet_input());
        CHECK(close(double(v.z), kArea * 100 * 0.01 / kMass * kDt, 0.01));
    }
    {   // wind along the normal: 0.5 rho A Cd v^2 per vertex, lift cancels
        ages_cloth_config cfg = quiet_config();
        cfg.drag = {1, 1};
        cfg.lift = {0.5f, 0.5f};
        StepInput in = quiet_input();
        in.wind_velocity = Vec3(0, 0, 100);
        const Vec3 v = one_step_velocity(cfg, in);
        CHECK(close(double(v.z), 0.5 * kDensity * kArea * 100 * 100 / kMass * kDt, 0.01));
    }
    {   // wind on the back face uses the outer drag
        ages_cloth_config cfg = quiet_config();
        cfg.drag = {1, 1};
        cfg.enable_outer_drag = 1;
        cfg.outer_drag = {2, 2};
        StepInput in = quiet_input();
        in.wind_velocity = Vec3(0, 0, -100);
        const Vec3 v = one_step_velocity(cfg, in);
        CHECK(close(double(v.z), -0.5 * kDensity * kArea * 2 * 100 * 100 / kMass * kDt, 0.01));
    }
    {   // a flat falling triangle reaches sqrt(2 m g / (rho A Cd))
        TestHost host;
        Sheet sheet(2, 10);
        make_triangle(sheet);
        const LodView& lod = sheet.finish();
        ages_cloth_config cfg = quiet_config();
        cfg.drag = {1, 1};
        Instance inst{ages::Host(&host.api)};
        CHECK(instance_init(inst, lod, cfg) == AGES_OK);
        steps(inst, still_input(), 600);
        const double terminal = sqrt(2 * kMass * 980.665 / (kDensity * kArea));
        CHECK(close(-double(inst.v[0].z), terminal, 0.05));
    }
    {   // one 1/30 s step is two 60 Hz periods: (1 - (1-d)^2) / (-2 ln(1-d)) of the velocity stays
        TestHost host;
        Sheet sheet(2, 10);
        make_triangle(sheet);
        const LodView& lod = sheet.finish();
        ages_cloth_config cfg = quiet_config();
        cfg.damping_coefficient = 0.5f;
        Instance inst{ages::Host(&host.api)};
        CHECK(instance_init(inst, lod, cfg) == AGES_OK);
        const StepInput in = quiet_input();
        steps(inst, in, 1);
        for (uint32_t i = 0; i < 3; ++i) inst.v[i] = Vec3(60, 0, 0);
        steps(inst, in, 1);
        CHECK(close(double(inst.v[0].x), 60 * 0.375 / log(2.0), 0.001));
    }
    {   // local damping removes that fraction of a radial (zero angular momentum) field
        TestHost host;
        Sheet sheet(4, 10);
        const LodView& lod = sheet.finish();
        const ages_cloth_config cfg = quiet_config();
        Instance inst{ages::Host(&host.api)};
        CHECK(instance_init(inst, lod, cfg) == AGES_OK);
        const Vec3 centre(15, 15, 0), drift(7, -3, 2);
        for (uint32_t i = 0; i < 16; ++i) inst.v[i] = inst.v_prev[i] = drift + (inst.x[i] - centre) * Real(2);
        ParticlesRange p = inst.particles();
        local_damping_apply(p, 0.5f);
        for (uint32_t i = 0; i < 16; ++i)
            CHECK((inst.v[i] - drift - (inst.x[i] - centre)).size() < 0.001f);
    }
    {   // local damping on a rigid rotation: 5.9's sign damps the spin, never adds to
        // it. One coefficient drives the linear and angular terms, so k removes 2k.
        TestHost host;
        Sheet sheet(4, 10);
        const LodView& lod = sheet.finish();
        const ages_cloth_config cfg = quiet_config();
        Instance inst{ages::Host(&host.api)};
        CHECK(instance_init(inst, lod, cfg) == AGES_OK);
        const Vec3 centre(15, 15, 0), spin(0, 0, 3), drift(7, -3, 2);
        for (uint32_t i = 0; i < 16; ++i)
            inst.v[i] = inst.v_prev[i] = drift + Vec3::cross(spin, inst.x[i] - centre);
        ParticlesRange p = inst.particles();
        local_damping_apply(p, 0.25f);
        for (uint32_t i = 0; i < 16; ++i)
            CHECK((inst.v[i] - drift - Vec3::cross(spin, inst.x[i] - centre) * Real(0.5)).size() < 0.01f);
    }
    printf("AGES-PASS ages_cloth_solver_forces\n");
    return 0;
}
