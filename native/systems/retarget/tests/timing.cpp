// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Prints the cost per character of the two range calls, on one thread: 100
// characters of a 30-bone humanoid. Build the release preset before quoting it.
#include <time.h>

#include "tests/retarget_scene.hpp"

using namespace rt_test;

namespace {

constexpr uint32_t kCharacters = 100, kRepeats = 10, kAutoRig = 20;

double now_us()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return double(t.tv_sec) * 1.0e6 + double(t.tv_nsec) * 1.0e-3;
}

// Goals that make every limb move, from the same input pose on every repeat.
void time_ik(Lib& lib, const Humanoid& h, ages_asset_id rig, const int32_t* goals, const char* label)
{
    const Space s = lib.space();
    static ages_ik_instance instances[kCharacters];
    static ages_transform input[kCharacters * kBones], poses[kCharacters * kBones];
    static ages_ik_goal goal[kCharacters * 4];
    static uint32_t pose_offsets[kCharacters], goal_offsets[kCharacters], goal_counts[kCharacters];
    const char* const bones[4] = {"hand_l", "hand_r", "foot_l", "foot_r"};
    for (uint32_t i = 0; i < kCharacters; ++i) {
        const ages_ik_instance_desc d = {sizeof d, AGES_IK_INSTANCE_DESC_VERSION, rig, i};
        CHECK(lib.api->ik_create(lib.ctx, &d, &instances[i]) == AGES_OK);
        h.model_pose(input + i * kBones);
        pose_offsets[i] = i * kBones;
        goal_offsets[i] = i * 4;
        goal_counts[i] = 4;
        for (uint32_t g = 0; g < 4; ++g) {
            ages_ik_goal& k = goal[i * 4 + g];
            k = ages_ik_goal();
            k.goal = uint32_t(goals[g]);
            k.enabled = 1;
            k.position_space = AGES_IK_SPACE_MODEL;
            k.rotation_space = AGES_IK_SPACE_ADDITIVE;
            k.position_alpha = 1.0f;
            const float spread = float(i % 7) * 3.0f;
            k.position = input[h.find(bones[g])].pos + s.forward() * s.cm(10.0f + spread) +
                         s.up() * s.cm(g < 2 ? -spread : spread);
            k.rotation = ages::dmath::quat_identity();
        }
    }
    ages_ik_frame f = {};
    f.size = sizeof f;
    f.version = AGES_IK_FRAME_VERSION;
    f.instances = instances;
    f.instance_count = kCharacters;
    f.poses = poses;
    f.pose_offsets = pose_offsets;
    f.goals = goal;
    f.goal_offsets = goal_offsets;
    f.goal_counts = goal_counts;
    double best = 1.0e30;
    for (uint32_t r = 0; r < kRepeats; ++r) {
        memcpy(poses, input, sizeof poses);
        const double start = now_us();
        lib.api->ik_solve_range(lib.ctx, &f, 0, kCharacters, 0);
        const double took = now_us() - start;
        best = took < best ? took : best;
    }
    printf("  ik_solve_range, %s: %.2f us/character\n", label, best / kCharacters);
    for (uint32_t i = 0; i < kCharacters; ++i) CHECK(lib.api->ik_destroy(lib.ctx, instances[i]) == AGES_OK);
}

void time_solvers(const ages_space& space)
{
    Lib lib(space);
    const Humanoid h(lib.space());
    h.add_to(lib, kSourceSkeleton);
    const HumanoidRig rig(lib.space(), h);
    rig.add_to(lib, kSourceRig, kSourceSkeleton);
    const int32_t written[4] = {kLeftHand, kRightHand, kLeftFoot, kRightFoot};
    time_ik(lib, h, kSourceRig, written, "full body, 4 goals, 20 iterations");

    ages_rig_auto_result result = {};
    result.size = sizeof result;
    result.version = AGES_RIG_AUTO_RESULT_VERSION;
    Blob blob;
    const ages_writer writer = blob.writer();
    CHECK(lib.api->rig_auto_create(lib.ctx, kSourceSkeleton, &result, &writer) == AGES_OK);
    lib.add(kAutoRig, blob);
    const char* const names[4] = {"LeftHandIK", "RightHandIK", "LeftFootIK", "RightFootIK"};
    int32_t created[4];
    for (int i = 0; i < 4; ++i)
        CHECK(lib.api->rig_find(lib.ctx, kAutoRig, 0, ages_name_id(names[i]), &created[i]) == AGES_OK);
    time_ik(lib, h, kAutoRig, created, "auto-created rig (10 sub-iterations)");
}

void time_retarget(const ages_space& space)
{
    Lib lib(space);
    const Space s = lib.space();
    const Humanoid a(s), b(s, 1.3f, 0.7f);
    add_rigs(lib, a, b);
    Stack stack(a, b);
    Blob cooked;
    stack.cook(lib, cooked);
    lib.add(kRetargeter, cooked);

    static ages_retarget_instance instances[kCharacters];
    static ages_transform source[kCharacters * kBones], target[kCharacters * kBones];
    static uint32_t offsets[kCharacters], curve_offsets[kCharacters], curve_counts[kCharacters];
    for (uint32_t i = 0; i < kCharacters; ++i) {
        const ages_retarget_instance_desc d = {sizeof d, AGES_RETARGET_INSTANCE_DESC_VERSION, kRetargeter, 0, 0, i};
        CHECK(lib.api->retarget_create(lib.ctx, &d, &instances[i]) == AGES_OK);
        walk_pose(s, a, 0.31f * float(i), source + i * kBones);
        offsets[i] = i * kBones;
        curve_offsets[i] = curve_counts[i] = 0;
    }
    ages_retarget_frame f = {};
    f.size = sizeof f;
    f.version = AGES_RETARGET_FRAME_VERSION;
    f.dt = 1.0f / 60.0f;
    f.instances = instances;
    f.instance_count = kCharacters;
    f.source_poses = source;
    f.source_offsets = offsets;
    f.source_curve_offsets = curve_offsets;
    f.source_curve_counts = curve_counts;
    f.target_poses = target;
    f.target_offsets = offsets;
    double best = 1.0e30;
    for (uint32_t r = 0; r < kRepeats; ++r) {
        const double start = now_us();
        lib.api->retarget_run_range(lib.ctx, &f, 0, kCharacters, 0);
        const double took = now_us() - start;
        best = took < best ? took : best;
    }
    printf("  retarget_run_range, default op stack: %.2f us/character\n", best / kCharacters);
}

}  // namespace

int main()
{
    const ages_space space = space_z_up_lh_cm();
    time_solvers(space);
    time_retarget(space);
    printf("AGES-PASS retarget_timing\n");
    return 0;
}
