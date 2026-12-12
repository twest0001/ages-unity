// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Timings for DESIGN section 10.1, printed and not gated: one 1,024-particle cape,
// then 32 of them with 8 workers. No colliders yet (Track B) and no deform timing
// (Track C).
#include <memory>
#include <time.h>

#include "tests/cloth_sheet.hpp"
#include "tests/parallel_host.hpp"

using namespace clt;

namespace {

double now_ms()
{
    timespec t = {};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return double(t.tv_sec) * 1.e3 + double(t.tv_nsec) * 1.e-6;
}

constexpr int kCapes = 32;
constexpr int kFrames = 120;

struct Capes {
    std::unique_ptr<Instance> inst[kCapes];
    StepInput in;
};

}  // namespace

int main()
{
    TestHost host;   // its allocator is only used on the main thread
    Sheet sheet(32, 2);
    sheet.pin(0);
    sheet.pin(31);
    sheet.add_tethers({0, 31});
    const LodView& lod = sheet.finish();
    const ages_cloth_config cfg = default_config();
    Capes capes;
    capes.in = still_input();
    for (int i = 0; i < kCapes; ++i) {
        capes.inst[i].reset(new Instance{ages::Host(&host.api)});
        CHECK(instance_init(*capes.inst[i], lod, cfg) == AGES_OK);
    }

    double start = now_ms();
    steps(*capes.inst[0], capes.in, kFrames);
    printf("cloth_perf: one cape %.4f ms per step (target 0.15)\n", (now_ms() - start) / kFrames);

    ages_host_api api = {};
    api.parallel_for = test_parallel_for;
    const Parallel items = {&api, 1, 2};
    start = now_ms();
    for (int f = 0; f < kFrames; ++f)
        parallel_chunks(items, kCapes, 1,
                        [](void* user, uint32_t, uint32_t begin, uint32_t end, uint32_t) {
                            Capes& c = *static_cast<Capes*>(user);
                            for (uint32_t i = begin; i < end; ++i) steps(*c.inst[i], c.in, 1);
                        }, &capes);
    printf("cloth_perf: %d capes %.4f ms per frame with 8 workers (target 1.5; includes thread start-up)\n", kCapes,
           (now_ms() - start) / kFrames);
    for (int i = 0; i < kCapes; ++i) CHECK(finite_state(*capes.inst[i]));
    printf("AGES-PASS ages_cloth_perf\n");
    return 0;
}
