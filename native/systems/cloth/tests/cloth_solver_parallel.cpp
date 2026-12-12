// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Serial and 1, 3 and 8 workers give the same bits inside one large cloth
// (A-solver.md line 6, the single-sheet half).
#include <string.h>

#include "tests/cloth_sheet.hpp"
#include "tests/parallel_host.hpp"

using namespace clt;

extern uint32_t g_test_workers;

static std::vector<unsigned char> run(const Parallel& par)
{
    TestHost host;
    Sheet sheet(64, 1);
    sheet.pin(0);
    sheet.pin(63);
    sheet.add_tethers({0, 63});
    const LodView& lod = sheet.finish();
    ages_cloth_config cfg = default_config();
    cfg.subdivision_count = 2;
    Instance inst{ages::Host(&host.api)};
    CHECK(instance_init(inst, lod, cfg) == AGES_OK);
    StepInput in = still_input();
    in.wind_velocity = Vec3(200, 100, 0);
    steps(inst, in, 120, par);
    CHECK(finite_state(inst));
    const size_t n = size_t(inst.particle_count()) * sizeof(Vec3);
    std::vector<unsigned char> bytes(2 * n);
    memcpy(bytes.data(), inst.x.data(), n);
    memcpy(bytes.data() + n, inst.v.data(), n);
    return bytes;
}

int main()
{
    const std::vector<unsigned char> serial = run(Parallel{nullptr, 0, 0});
    ages_host_api api = {};
    api.parallel_for = test_parallel_for;
    for (uint32_t workers : {1u, 3u, 8u}) {
        g_test_workers = workers;
        CHECK(run(Parallel{&api, 1, 1}) == serial);
    }
    printf("AGES-PASS ages_cloth_solver_parallel\n");
    return 0;
}
