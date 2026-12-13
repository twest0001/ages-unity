// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A crowd of humanoids with the full goal set, timed on one thread and on several.
#include <chrono>
#include <thread>
#include <vector>

#include "tests/ik_test.hpp"

using namespace ik_test;

namespace {

double now_ms()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace

int main()
{
    Lib lib(space_y_up_lh_m());
    const Humanoid hum(lib.space());
    const Space sp = lib.space();
    const uint32_t N = 1000;
    std::vector<ages_ikx_character> chars(N);
    for (auto& c : chars) CHECK(lib.api->character_create(lib.ctx, &hum.desc, &c) == AGES_OK);
    std::vector<ages_transform> poses(size_t(N) * kBoneCount);
    std::vector<uint32_t> pose_offsets(N), goal_offsets(N), goal_counts(N);
    const uint32_t per = 7;
    std::vector<ages_ikx_goal> goals(size_t(N) * per);
    std::vector<ages_ikx_result> results(goals.size());
    for (uint32_t i = 0; i < N; ++i) {
        pose_offsets[i] = i * kBoneCount;
        goal_offsets[i] = i * per;
        goal_counts[i] = per;
        memcpy(&poses[size_t(i) * kBoneCount], hum.ref, sizeof hum.ref);
        ages_ikx_goal* g = &goals[size_t(i) * per];
        memset(g, 0, sizeof(ages_ikx_goal) * per);
        const float h = 0.04f * float(i % 5);
        for (int f = 0; f < 2; ++f) {
            g[f].kind = AGES_IKX_GOAL_FOOT; g[f].index = uint32_t(f); g[f].weight = 1; g[f].flags = AGES_IKX_GF_GROUND;
            g[f].position = sp.up() * (f ? -h : h); g[f].axis = sp.up();
        }
        g[2].kind = AGES_IKX_GOAL_LIMB; g[2].index = kArmL; g[2].weight = 1; g[2].position = hum.pos(-0.25f, 1.25f, 0.35f); g[2].rotation = {0, 0, 0, 1};
        g[3].kind = AGES_IKX_GOAL_GRIP; g[3].index = 1; g[3].weight = 1; g[3].position = hum.pos(0.2f, 1.25f, 0.32f);
        g[3].axis = sp.forward(); g[3].radius = 0.018f; g[3].curl = 1; g[3].rotation = {0, 0, 0, 1};
        g[4].kind = AGES_IKX_GOAL_AIM; g[4].index = 0; g[4].weight = 1; g[4].position = hum.pos(2, 1.5f, 3);
        g[5].kind = AGES_IKX_GOAL_FBIK; g[5].index = kHandL; g[5].weight = 0.0f;  // inert effector: the solver returns early
        g[6].kind = AGES_IKX_GOAL_LIMB; g[6].index = kArmR; g[6].weight = 0.0f; g[6].position = hum.pos(0.3f, 1.2f, 0.3f);
    }
    ages_ikx_frame f = {};
    f.size = sizeof f;
    f.version = AGES_IKX_FRAME_VERSION;
    f.delta_time = 1.0f / 60.0f;
    f.characters = chars.data();
    f.count = N;
    f.poses = poses.data();
    f.pose_offsets = pose_offsets.data();
    f.goals = goals.data();
    f.goal_offsets = goal_offsets.data();
    f.goal_counts = goal_counts.data();
    f.results = results.data();

    auto run = [&](uint32_t threads) {
        for (uint32_t i = 0; i < N; ++i) memcpy(&poses[size_t(i) * kBoneCount], hum.ref, sizeof hum.ref);
        const double t0 = now_ms();
        if (threads <= 1) {
            lib.api->solve_range(lib.ctx, &f, 0, N, 0);
        } else {
            std::vector<std::thread> pool;
            for (uint32_t t = 0; t < threads; ++t)
                pool.emplace_back([&, t] { lib.api->solve_range(lib.ctx, &f, N * t / threads, N * (t + 1) / threads, t); });
            for (auto& th : pool) th.join();
        }
        return now_ms() - t0;
    };
    run(1);  // warm up
    double best1 = 1e9, best4 = 1e9;
    for (int i = 0; i < 5; ++i) best1 = best1 < run(1) ? best1 : run(1);
    for (int i = 0; i < 5; ++i) best4 = best4 < run(4) ? best4 : run(4);
    printf("ik timing: %u humanoids (%u goals each: 2 feet, limb, grip with 15 finger joints, aim): %.2f ms on 1 thread (%.1f us each), %.2f ms on 4 threads\n",
           N, per, best1, best1 * 1000.0 / N, best4);
    // Results must not depend on how the work was split.
    std::vector<ages_transform> serial(poses);
    run(1);
    serial = poses;
    run(4);
    CHECK(memcmp(serial.data(), poses.data(), serial.size() * sizeof(ages_transform)) == 0);
#ifdef NDEBUG
    CHECK(best1 < 200.0);  // a bound for optimised builds only; the sanitizer build is far slower
#endif
    for (auto& c : chars) CHECK(lib.api->character_destroy(lib.ctx, c) == AGES_OK);
    return 0;
}
