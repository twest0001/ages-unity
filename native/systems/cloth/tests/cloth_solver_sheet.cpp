// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A 32 x 32 sheet pinned at two corners settles under gravity (A-solver.md line 1).
#include "tests/cloth_sheet.hpp"

using namespace clt;

static void run(int substeps, int iterations)
{
    TestHost host;
    Sheet sheet(32, 2);
    sheet.pin(0);
    sheet.pin(31);
    sheet.add_tethers({0, 31});
    const LodView& lod = sheet.finish();
    ages_cloth_config cfg = default_config();
    cfg.subdivision_count = substeps;
    cfg.iteration_count = iterations;
    Instance inst{ages::Host(&host.api)};
    CHECK(instance_init(inst, lod, cfg) == AGES_OK);
    const StepInput in = still_input();
    steps(inst, in, 1800);   // 4 x 2 solves keep more of the swing than 1 x 1
    CHECK(finite_state(inst));
    double mean, worst;
    edge_strain(inst, mean, worst);
    printf("sheet %dx%d: mean strain %.4f, worst %.4f\n", substeps, iterations, mean, worst);
    CHECK(mean < 0.01);
    double speed = 0;
    for (int i = 0; i < inst.particle_count(); ++i) speed += double(inst.v[uint32_t(i)].size());
    CHECK(speed / inst.particle_count() < 5.0);   // cm/s: settled
    CHECK(inst.x[0].size() == 0);                 // the pinned corner did not move
}

int main()
{
    run(1, 1);
    run(4, 2);
    printf("AGES-PASS ages_cloth_solver_sheet\n");
    return 0;
}
