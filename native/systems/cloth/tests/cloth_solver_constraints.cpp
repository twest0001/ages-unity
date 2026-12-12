// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Tethers, max distance, backstop, anim drive and XPBD hold (A-solver.md line 2,
// without the bending-element part).
#include "tests/cloth_sheet.hpp"

#include "ages/epic/ages_cloth_config.h"

using namespace clt;

int main()
{
    TestHost host;
    const ages::Host h(&host.api);
    const StepInput in = still_input();
    {   // tethers keep every particle within its tether length
        Sheet sheet(8, 5);
        sheet.pin(0);
        sheet.add_tethers({0});
        const LodView& lod = sheet.finish();
        const ages_cloth_config cfg = default_config();
        Instance inst{h};
        CHECK(instance_init(inst, lod, cfg) == AGES_OK);
        steps(inst, in, 240);
        for (const Tether& t : sheet.tethers) {
            const float d = (inst.x[uint32_t(t.dynamic)] - inst.x[uint32_t(t.kinematic)]).size();
            CHECK(d <= t.reference_length * 1.1f);   // 5.9 projects tethers once per substep, before the springs
        }
    }
    {   // max distance
        Sheet sheet(8, 5);
        sheet.pin(0);
        sheet.add_map(AGES_CLOTH_MAP_MAX_DISTANCE, 3);
        const LodView& lod = sheet.finish();
        const ages_cloth_config cfg = default_config();
        Instance inst{h};
        CHECK(instance_init(inst, lod, cfg) == AGES_OK);
        steps(inst, in, 240);
        for (int i = 0; i < 64; ++i)
            CHECK((inst.x[uint32_t(i)] - inst.animation_positions[uint32_t(i)]).size() <= 3.01f);
    }
    {   // backstop: sphere of radius 4 below each rest position, offset 0
        Sheet sheet(8, 5);
        sheet.pin(0);
        sheet.add_map(AGES_CLOTH_MAP_BACKSTOP_RADIUS, 4);
        const LodView& lod = sheet.finish();
        const ages_cloth_config cfg = default_config();
        Instance inst{h};
        CHECK(instance_init(inst, lod, cfg) == AGES_OK);
        steps(inst, in, 120);
        for (int i = 1; i < 64; ++i) {
            const Vec3 centre = inst.animation_positions[uint32_t(i)] - Vec3(0, 0, 4);
            CHECK((inst.x[uint32_t(i)] - centre).size() >= 3.99f);
        }
    }
    {   // legacy backstop: the offset distance includes the radius, so offset 4 is the same sphere
        Sheet sheet(8, 5);
        sheet.pin(0);
        sheet.add_map(AGES_CLOTH_MAP_BACKSTOP_RADIUS, 4);
        sheet.add_map(AGES_CLOTH_MAP_BACKSTOP_DISTANCE, 4);
        const LodView& lod = sheet.finish();
        ages_cloth_config cfg = default_config();
        cfg.use_legacy_backstop = 1;
        Instance inst{h};
        CHECK(instance_init(inst, lod, cfg) == AGES_OK);
        steps(inst, in, 120);
        for (int i = 1; i < 64; ++i) {
            const Vec3 centre = inst.animation_positions[uint32_t(i)] - Vec3(0, 0, 4);
            CHECK((inst.x[uint32_t(i)] - centre).size() >= 3.99f);
        }
    }
    {   // anim drive converges to the pose
        Sheet sheet(8, 5);
        sheet.pin(0);
        const LodView& lod = sheet.finish();
        ages_cloth_config cfg = default_config();
        cfg.anim_drive_stiffness = {1, 1};
        cfg.anim_drive_damping = {0, 0};
        Instance inst{h};
        CHECK(instance_init(inst, lod, cfg) == AGES_OK);
        steps(inst, in, 120);
        for (int i = 0; i < 64; ++i)
            CHECK((inst.x[uint32_t(i)] - inst.animation_positions[uint32_t(i)]).size() < 0.1f);
    }
    {   // XPBD: one hanging spring stretches by m g / k
        Sheet sheet(2, 10);
        sheet.positions = {Vec3(0, 0, 0), Vec3(0, 0, -10), Vec3(1, 0, 0), Vec3(1, 0, -10)};
        sheet.pin(0);
        sheet.pin(2);
        sheet.tris = {Tri{{0, 1, 2}}};   // vertex 3 is unused
        sheet.crossing.clear();
        sheet.bending.clear();
        const LodView& lod = sheet.finish();
        ages_cloth_config cfg = default_config();
        cfg.use_xpbd_constraints = 1;
        cfg.edge_stiffness = {100, 100};
        cfg.area_stiffness = {0, 0};
        cfg.drag = {0, 0};
        cfg.lift = {0, 0};
        cfg.damping_coefficient = 0.01f;   // strong global damping would scale gravity
        cfg.iteration_count = 100;   // two near-parallel springs converge slowly
        cfg.max_iteration_count = 100;
        Instance inst{h};
        CHECK(instance_init(inst, lod, cfg) == AGES_OK);
        steps(inst, in, 1800);
        // Particle 1 hangs from two springs: one vertical (to 0), one slanted (to 2).
        double up_force = 0;
        for (int pinned : {0, 2}) {
            const Vec3 d = inst.x[uint32_t(pinned)] - inst.x[1];
            const double rest = (sheet.positions[size_t(pinned)] - sheet.positions[1]).size();
            up_force += 100.0 * (double(d.size()) - rest) * double(d.z) / double(d.size());
        }
        const double weight = 0.001 * 980.665;
        printf("xpbd: spring force %.4f, weight %.4f\n", up_force, weight);
        CHECK(fabs(up_force - weight) < 0.02 * weight);
    }
    {   // XPBD area and bending elements hold the same square once they are stiff
        Sheet sheet(9, 2);
        for (int i = 0; i < 81; ++i)
            if (i < 9 || i >= 72 || i % 9 == 0 || i % 9 == 8) sheet.pin(i);
        const LodView& lod = sheet.finish();
        ages_cloth_config cfg = default_config();
        cfg.use_bending_elements = 1;
        cfg.use_xpbd_constraints = 1;
        cfg.edge_stiffness = {1.e4f, 1.e4f};
        cfg.area_stiffness = {1.e4f, 1.e4f};
        cfg.bending_stiffness = {100, 100};
        cfg.iteration_count = 10;
        Instance inst{h};
        CHECK(instance_init(inst, lod, cfg) == AGES_OK);
        steps(inst, in, 240);
        CHECK(finite_state(inst));
        for (int i = 0; i < 81; ++i) CHECK(inst.x[uint32_t(i)].z > -1.0f);
    }
    {   // area and bending elements keep a square pinned on its border flat within 1 cm
        Sheet sheet(9, 2);
        for (int i = 0; i < 81; ++i)
            if (i < 9 || i >= 72 || i % 9 == 0 || i % 9 == 8) sheet.pin(i);
        const LodView& lod = sheet.finish();
        ages_cloth_config cfg = default_config();
        cfg.use_bending_elements = 1;
        cfg.iteration_count = cfg.max_iteration_count = 10;   // one PBD iteration leaves about 3.6 cm of sag
        Instance inst{h};
        CHECK(instance_init(inst, lod, cfg) == AGES_OK);
        steps(inst, in, 240);
        CHECK(finite_state(inst));
        for (int i = 0; i < 81; ++i) CHECK(inst.x[uint32_t(i)].z > -1.0f);
    }
    printf("AGES-PASS ages_cloth_solver_constraints\n");
    return 0;
}
