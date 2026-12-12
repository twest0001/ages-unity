// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The ABI glue's frame rules: gravity override and scale, iteration counts, dt
// teleport, per-item errors, and `step` against `step_range` for 32 capes at 1, 3
// and 8 workers (A-solver.md lines 3, 4, 6 and 9, the parts that need instances).
#include <math.h>

#include "tests/cloth_abi.hpp"

using namespace clt;

extern uint32_t g_test_workers;

namespace {

bool close_to(double got, double want) { return fabs(got - want) <= 0.001 * fabs(want) + 1.e-9; }

void gravity()
{
    AbiCloth world(4, 5, false);
    world.spawn(1);
    ages_cloth_config cfg = world.config;
    cfg.damping_coefficient = 0;
    cfg.drag = {0, 0};
    cfg.lift = {0, 0};
    // At 1/30 s the 5.9 time-step smoothing (which starts there) leaves dt unchanged.
    world.items[0].dt = 1.f / 30.f;
    const auto velocity = [&](const ages_cloth_config& c) {
        CHECK(world.api->instance_set_config(world.ctx, world.instances[0], &c) == AGES_OK);
        const ages_cloth_command reset = {world.instances[0], AGES_CLOTH_CMD_RESET, 0};
        CHECK(world.api->instances_command(world.ctx, &reset, 1) == AGES_OK);
        world.step();
        return double(world.sim(0).v[0].z);
    };
    cfg.gravity_scale = 0.5f;
    CHECK(close_to(velocity(cfg), -0.5 * 980.665 / 30));
    cfg.use_gravity_override = 1;
    cfg.gravity = ages_vec3{0, 0, -100};
    CHECK(close_to(velocity(cfg), -100.0 / 30));
}

void iterations_and_teleport()
{
    AbiCloth world(4, 5);
    world.spawn(1);
    ages_cloth_config cfg = world.config;
    cfg.iteration_count = 2;
    cfg.subdivision_count = 4;
    CHECK(world.api->instance_set_config(world.ctx, world.instances[0], &cfg) == AGES_OK);
    const struct {
        float dt;
        uint32_t iterations;
    } cases[] = {{1.f / 60.f, 2}, {1.f / 30.f, 4}, {1.f / 120.f, 1}, {0.2f, 10}};
    for (const auto& c : cases) {
        world.items[0].dt = c.dt;
        for (int i = 0; i < 100; ++i) world.step(0);   // no clamp; let the smoothed dt settle
        CHECK(world.results[0].iterations_used == c.iterations);
        CHECK(world.results[0].substeps_used == 4);
        CHECK(!(world.results[0].flags & AGES_CLOTH_STATE_TELEPORTED));
    }
    world.items[0].dt = 1.f / 30.f;
    for (int i = 0; i < 100; ++i) world.step();
    world.items[0].dt = 0.1f;   // more than 1.5 x max_dt
    world.step();
    CHECK(world.results[0].flags & AGES_CLOTH_STATE_TELEPORTED);
    CHECK(world.results[0].iterations_used == 4);   // dt clamped to max_dt

    // Disabled for two steps, then enabled: the next step starts from the pose.
    const ages_cloth_command off = {world.instances[0], AGES_CLOTH_CMD_DISABLE, 0};
    const ages_cloth_command on = {world.instances[0], AGES_CLOTH_CMD_ENABLE, 0};
    world.items[0].dt = 1.f / 60.f;
    CHECK(world.api->instances_command(world.ctx, &off, 1) == AGES_OK);
    world.step();
    world.step();
    CHECK(world.api->instances_command(world.ctx, &on, 1) == AGES_OK);
    world.step();
    CHECK(world.results[0].flags & AGES_CLOTH_STATE_RESET);
    world.step();
    CHECK(!(world.results[0].flags & AGES_CLOTH_STATE_RESET));
}

void item_errors()
{
    AbiCloth world(4, 5);
    world.spawn(2);
    world.step();
    const Vec3 before = world.sim(0).x[15];

    world.items[0].component_to_world.pos.x = __builtin_nanf("");
    world.step();
    CHECK(world.results[0].result == AGES_ERR_INVALID_ARG && world.results[1].result == AGES_OK);
    CHECK(world.sim(0).x[15].z == before.z);
    world.items[0].component_to_world.pos.x = 0;

    world.items[0].bone_offset = 100;
    world.step();
    CHECK(world.results[0].result == AGES_ERR_INVALID_ARG);
    world.items[0].bone_offset = 0;

    world.items[1].instance = world.instances[0];
    const ages_cloth_step_frame twice = world.frame();
    CHECK(world.api->step(world.ctx, &twice) == AGES_ERR_INVALID_ARG);

    world.items[1].instance.id = 12345u + (uint64_t(9) << 32);
    world.step();
    CHECK(world.results[1].result == AGES_ERR_INVALID_HANDLE && world.results[0].result == AGES_OK);
}

// 0 = step_range one item at a time; otherwise `step` with that many workers.
std::vector<uint8_t> capes(uint32_t workers)
{
    AbiCloth world(16, 3);
    world.spawn(32);
    if (workers) {
        g_test_workers = workers;
        world.host.api.flags = AGES_HOST_FLAG_FRAME_PARALLEL;
    }
    for (int s = 0; s < 600; ++s) {
        for (size_t i = 0; i < world.items.size(); ++i) {
            world.items[i].component_to_world.pos.x = float(sin(double(s) * 0.05 + double(i))) * 20.f;
            world.items[i].wind_velocity = ages_vec3{0, float(50 + int(i)), 0};
        }
        if (workers) {
            world.step();
        } else {
            const ages_cloth_step_frame f = world.frame();
            for (uint32_t i = 0; i < f.item_count; ++i)
                CHECK(world.api->step_range(world.ctx, &f, i, i + 1, 0) == AGES_OK);
        }
    }
    for (int i = 0; i < 32; ++i) CHECK(finite_state(world.sim(i)));
    return world.save();
}

}  // namespace

int main()
{
    gravity();
    iterations_and_teleport();
    item_errors();
    const std::vector<uint8_t> by_range = capes(0);
    for (uint32_t workers : {1u, 3u, 8u}) CHECK(capes(workers) == by_range);
    printf("AGES-PASS ages_cloth_solver_frame\n");
    return 0;
}
