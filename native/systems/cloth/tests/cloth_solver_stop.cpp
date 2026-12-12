// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A step with no time (NO_SIMULATE: off-screen, far away) must leave the particles where they were:
// a cloth that creeps while it is stopped is thrown back into place when it resumes.
#include <math.h>
#include <memory>

#include "tests/cloth_abi.hpp"
#include "tests/cloth_sheet.hpp"
#include "tests/parallel_host.hpp"

using namespace clt;

namespace {

float lowest(const Instance& inst)
{
    float z = 1.e30f;
    for (int32_t i = 0; i < inst.particle_count(); ++i) z = inst.x[uint32_t(i)].z < z ? inst.x[uint32_t(i)].z : z;
    return z;
}

}  // namespace

int main()
{
    TestHost host;
    Sheet sheet(32, 2);
    sheet.pin(0);
    sheet.pin(31);
    sheet.add_tethers({0, 31});
    const LodView& lod = sheet.finish();
    const ages_cloth_config cfg = default_config();
    Instance inst{ages::Host(&host.api)};
    CHECK(instance_init(inst, lod, cfg) == AGES_OK);

    StepInput in = still_input();
    steps(inst, in, 120);
    const float before = lowest(inst);

    StepInput stopped = in;
    stopped.delta_time = 0;
    steps(inst, stopped, 120);
    const float after = lowest(inst);
    printf("cloth_solver_stop: lowest point %.5f before, %.5f after 120 stopped steps\n", double(before), double(after));
    CHECK(fabsf(after - before) < 1.e-4f * fmaxf(1.f, fabsf(before)));
    CHECK(finite_state(inst));

    steps(inst, in, 1);   // resuming does not throw it
    CHECK(fabsf(lowest(inst) - before) < 0.02f * fmaxf(1.f, fabsf(before)));

    // The same through the ABI: an item flagged NO_SIMULATE.
    AbiCloth world(8, 3);
    world.config.use_local_space_simulation = 1;   // (a world reference that never moves; see also the angle check below)
    world.config.max_iteration_count = 12; world.config.iteration_count = 6; world.config.subdivision_count = 2; world.config.dynamic_substep_delta_time = 1.f / 60.f;
    world.config.linear_velocity_scale = {0.75f, 0.75f, 0.75f}; world.config.angular_velocity_scale = 0.75f;
    world.spawn(1);
    world.items[0].dt = 1.f / 60.f;
    world.items[0].component_to_world.scale = ages_vec3{2, 2, 2};
    world.items[0].component_to_world.pos = ages_vec3{100, 50, 30};
    for (int i = 0; i < 100; ++i) world.step();
    float low = 1.e30f;
    for (int32_t i = 0; i < world.sim(0).particle_count(); ++i) low = fminf(low, world.sim(0).x[uint32_t(i)].z);
    world.items[0].flags = AGES_CLOTH_STEP_NO_SIMULATE;
    for (int i = 0; i < 100; ++i) world.step();
    float low2 = 1.e30f;
    for (int32_t i = 0; i < world.sim(0).particle_count(); ++i) low2 = fminf(low2, world.sim(0).x[uint32_t(i)].z);
    printf("cloth_solver_stop: abi lowest %.5f before, %.5f after 100 NO_SIMULATE steps\n", double(low), double(low2));
    CHECK(fabsf(low2 - low) < 1.e-4f * fmaxf(1.f, fabsf(low)));
    // The angle of a rotation that is almost nothing is almost nothing (acos of a rounded 1 was 4e-4 rad).
    const Rotation3 noisy{0, 0, 0, 0.99999994f};
    CHECK(noisy.get_angle() < 1.e-5f);
    printf("AGES-PASS ages_cloth_solver_stop\n");
    return 0;
}
