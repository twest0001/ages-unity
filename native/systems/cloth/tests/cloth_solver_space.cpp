// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Reference-space velocity scales, teleport and reset (part of A-solver.md line 4;
// the component stands in for the reference bone).
#include "tests/cloth_sheet.hpp"

using namespace clt;

int main()
{
    TestHost host;
    const ages::Host h(&host.api);
    Sheet sheet(8, 5);
    sheet.pin(0);
    sheet.pin(7);
    const LodView& lod = sheet.finish();

    // World position of a particle: solver space is relative to the component.
    auto world = [](const Instance& inst, int i) { return inst.x[uint32_t(i)] + inst.local_space_location; };

    {   // velocity scales 0: the cloth moves rigidly with the component
        ages_cloth_config cfg = default_config();
        cfg.linear_velocity_scale = {0, 0, 0};
        cfg.angular_velocity_scale = 0;
        Instance inst{h}, still{h};
        CHECK(instance_init(inst, lod, cfg) == AGES_OK && instance_init(still, lod, cfg) == AGES_OK);
        StepInput in = still_input();
        for (int s = 0; s < 60; ++s) {
            steps(still, in, 1);
            StepInput moving = in;
            moving.component_to_world.translation = Vec3(Real(s) * 3, 0, 0);
            steps(inst, moving, 1);
        }
        for (int i = 0; i < 64; ++i)
            CHECK((world(inst, i) - Vec3(59 * 3, 0, 0) - world(still, i)).size() < 0.05f);
    }
    {   // teleport keeps the shape; teleport-reset returns to the pose
        const ages_cloth_config cfg = default_config();
        Instance inst{h}, still{h};   // the twin never moves: a teleport must not add motion
        CHECK(instance_init(inst, lod, cfg) == AGES_OK && instance_init(still, lod, cfg) == AGES_OK);
        StepInput in = still_input();
        steps(inst, in, 120);
        steps(still, in, 121);
        in.component_to_world.translation = Vec3(1000, 0, 0);
        in.teleport = 1;
        in.velocity_scale = 0;
        steps(inst, in, 1);
        CHECK(inst.state_flags & AGES_CLOTH_STATE_TELEPORTED);
        CHECK((world(inst, 63) - Vec3(1000, 0, 0) - world(still, 63)).size() < 0.05f);
        in.teleport = 2;
        in.delta_time = 0;
        steps(inst, in, 1);
        CHECK(inst.state_flags & AGES_CLOTH_STATE_RESET);
        CHECK((world(inst, 63) - Vec3(1035, 35, 0)).size() < 0.01f);
    }
    printf("AGES-PASS ages_cloth_solver_space\n");
    return 0;
}
