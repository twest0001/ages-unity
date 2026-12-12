// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Rig cooking, IK instances and the solvers through the public API.
#include <initializer_list>

#include "tests/retarget_test.hpp"

using namespace rt_test;

namespace {

constexpr ages_asset_id kSkeleton = 1, kRig = 2;

void setup(Lib& lib, const Humanoid& h, const HumanoidRig& rig)
{
    h.add_to(lib, kSkeleton);
    rig.add_to(lib, kRig, kSkeleton);
}

void test_rig_queries(const ages_space& space)
{
    Lib lib(space);
    const Humanoid h(lib.space());
    const HumanoidRig rig(lib.space(), h);
    setup(lib, h, rig);

    uint32_t goals = 0, chains = 0, solvers = 0;
    CHECK(lib.api->rig_counts(lib.ctx, kRig, &goals, &chains, &solvers) == AGES_OK);
    CHECK(goals == kGoalCount && chains == 7 && solvers == 1);
    int32_t index = -1;
    CHECK(lib.api->rig_find(lib.ctx, kRig, 1, ages_name_id("LeftLeg"), &index) == AGES_OK && index == 4);
    CHECK(lib.api->rig_find(lib.ctx, kRig, 0, ages_name_id("Nope"), &index) == AGES_ERR_NOT_FOUND);
    char name[32];
    CHECK(lib.api->rig_name(lib.ctx, kRig, 0, kRightFoot, name, sizeof name) == AGES_OK);
    CHECK(strcmp(name, "RightFootGoal") == 0);
    CHECK(lib.api->rig_name(lib.ctx, kRig, 0, kRightFoot, name, 3) == AGES_ERR_BUFFER_TOO_SMALL);

    // The rig holds its skeleton; an instance holds the rig.
    CHECK(lib.api->asset_unregister(lib.ctx, kSkeleton) == AGES_ERR_STATE);
    {
        Instance a(lib, h, kRig);
        CHECK(lib.api->asset_unregister(lib.ctx, kRig) == AGES_ERR_STATE);
        CHECK(lib.api->ik_destroy(lib.ctx, a.handle) == AGES_OK);
        CHECK(lib.api->ik_destroy(lib.ctx, a.handle) == AGES_ERR_INVALID_HANDLE);
        a.solve();  // a stale handle is skipped
    }
    CHECK(lib.api->asset_unregister(lib.ctx, kRig) == AGES_OK);
    CHECK(lib.api->asset_unregister(lib.ctx, kSkeleton) == AGES_OK);
}

void test_full_body(const ages_space& space)
{
    Lib lib(space);
    const Space s = lib.space();
    const Humanoid h(s);
    const HumanoidRig rig(lib.space(), h);
    setup(lib, h, rig);

    // No goals: the pose is not touched.
    Instance rest(lib, h, kRig);
    rest.solve();
    for (uint32_t i = 0; i < kBones; ++i) CHECK(distance(rest.pose[i].pos, h.model[i].t) < s.cm(0.001f));

    // Four reachable goals.
    Instance a(lib, h, kRig);
    const auto offset = [&](float r, float u, float f) { return s.from_components(r, u, f) * s.cm(1.0f); };
    // Each goal leaves its limb clearly bent (60 to 80 percent of full length).
    const ages_vec3 targets[kGoalCount] = {
        h.model[h.find("hand_l")].t + offset(30, -18, 25), h.model[h.find("hand_r")].t + offset(-28, -22, 22),
        h.model[h.find("foot_l")].t + offset(0, 20, 10), h.model[h.find("foot_r")].t + offset(2, 15, -5)};
    for (uint32_t g = 0; g < kGoalCount; ++g) a.goal(g, targets[g]);
    a.solve();
    a.check_finite();
    const char* ends[kGoalCount] = {"hand_l", "hand_r", "foot_l", "foot_r"};
    float worst = 0.0f;
    for (uint32_t g = 0; g < kGoalCount; ++g) {
        worst = fmaxf(worst, distance(a.at(ends[g]), targets[g]) / s.cm(1.0f));
    }
    printf("  full body: worst goal error %.4f cm\n", worst);
    CHECK(worst <= 0.1f);  // 1 mm in the default 20 iterations

    // A longer reach, to a nearly straight arm, converges more slowly.
    Instance reach_far(lib, h, kRig);
    const ages_vec3 long_reach = h.model[h.find("hand_r")].t + offset(-15, -25, 15);
    for (uint32_t g = 0; g < kGoalCount; ++g)
        reach_far.goal(g, g == kRightHand ? long_reach : targets[g] + offset(g == kLeftHand ? 5 : 0, 0, 0));
    reach_far.solve();
    reach_far.check_finite();
    const float long_error = distance(reach_far.at("hand_r"), long_reach) / s.cm(1.0f);
    printf("  full body: long reach error %.4f cm\n", long_error);
    CHECK(long_error <= 0.25f);

    // Out of reach: the arm straightens toward the goal.
    Instance far(lib, h, kRig);
    far.goal(kLeftHand, h.model[h.find("hand_l")].t + offset(-400, 0, 0));
    far.solve();
    far.check_finite();
    const float arm = distance(h.model[h.find("upperarm_l")].t, h.model[h.find("lowerarm_l")].t) +
                      distance(h.model[h.find("lowerarm_l")].t, h.model[h.find("hand_l")].t);
    const float reach = distance(far.at("upperarm_l"), far.at("hand_l")) / arm;
    printf("  full body: unreachable arm extension %.4f\n", reach);
    CHECK(reach > 0.99f && reach < 1.01f);
}

void test_limb(const ages_space& space)
{
    Lib lib(space);
    const Space s = lib.space();
    const Humanoid h(s);
    HumanoidRig rig(s, h);
    ages_limb_solver_settings limb = {};
    limb.size = sizeof limb;
    limb.version = AGES_LIMB_SOLVER_SETTINGS_VERSION;
    limb.start_bone = h.find("thigh_l");
    limb.end_bone = h.find("foot_l");
    limb.goal = kLeftFoot;
    limb.reach_precision = s.cm(0.001f);
    // Bind rotations are identity, so the knee's side axis is a model axis.
    const ages_vec3 right = s.right();
    limb.hinge_axis = fabsf(right.x) > 0.5f ? AGES_BONE_AXIS_X
                      : fabsf(right.y) > 0.5f ? AGES_BONE_AXIS_Y
                                              : AGES_BONE_AXIS_Z;
    limb.max_iterations = 12;
    limb.min_rotation_angle = Space::deg(15.0f);
    limb.average_pull = 1;
    limb.pull_distribution = 0.5f;
    limb.reach_step_alpha = 0.7f;
    limb.twist_forward_axis = AGES_BONE_AXIS_Y;
    rig.solver = {AGES_IK_SOLVER_LIMB, 1, &limb};
    setup(lib, h, rig);

    const ages_vec3 foot = h.model[h.find("foot_l")].t;
    for (int step = 0; step < 4; ++step) {
        Instance a(lib, h, kRig);
        const ages_vec3 target = foot + (s.up() * float(8 + 6 * step) + s.forward() * float(-12 + 9 * step)) * s.cm(1);
        a.goal(kLeftFoot, target);
        a.solve();
        a.check_finite();
        CHECK(distance(a.at("foot_l"), target) <= s.cm(0.01f));
        // The knee stays in the plane normal to the hinge axis.
        const float sideways = ages::dmath::dot(a.at("calf_l") - a.at("thigh_l"), s.right()) / s.cm(1.0f);
        CHECK(fabsf(sideways) < 0.05f);
        CHECK(lib.api->ik_destroy(lib.ctx, a.handle) == AGES_OK);
    }
}

void test_state_and_overrides(const ages_space& space)
{
    Lib lib(space);
    const Space s = lib.space();
    const Humanoid h(s);
    const HumanoidRig rig(lib.space(), h);
    setup(lib, h, rig);
    Instance a(lib, h, kRig);
    Instance b(lib, h, kRig);
    CHECK(lib.api->ik_destroy(lib.ctx, a.handle) == AGES_OK);  // leave a hole in the pool

    ages_fbik_settings changed = rig.fbik;
    changed.iterations = 3;
    ages_rig_solver_desc override_desc = {AGES_IK_SOLVER_FULL_BODY, 1, &changed};
    CHECK(lib.api->ik_set_solver(lib.ctx, b.handle, 0, &override_desc) == AGES_OK);
    CHECK(lib.api->ik_set_solver(lib.ctx, b.handle, 1, &override_desc) == AGES_ERR_INVALID_ARG);
    changed.root_bone = 1000;
    CHECK(lib.api->ik_set_solver(lib.ctx, b.handle, 0, &override_desc) == AGES_ERR_INVALID_ARG);
    override_desc.kind = AGES_IK_SOLVER_LIMB;
    CHECK(lib.api->ik_set_solver(lib.ctx, b.handle, 0, &override_desc) == AGES_ERR_INVALID_ARG);

    Blob state;
    ages_writer writer = state.writer();
    CHECK(lib.desc->state_save(lib.ctx, &writer) == AGES_OK);

    Lib other(space);
    CHECK(other.desc->state_load(other.ctx, state.data, state.size) == AGES_ERR_NOT_FOUND);  // no assets yet
    setup(other, h, rig);
    CHECK(other.desc->state_load(other.ctx, state.data, state.size) == AGES_OK);
    Blob again;
    writer = again.writer();
    CHECK(other.desc->state_save(other.ctx, &writer) == AGES_OK);
    CHECK(again.size == state.size && memcmp(again.data, state.data, state.size) == 0);

    // The loaded instance continues exactly like the original.
    const ages_vec3 target = h.model[h.find("hand_r")].t + s.forward() * s.cm(30.0f);
    b.goal(kRightHand, target);
    b.solve();
    ages_transform first[kBones];
    memcpy(first, b.pose, sizeof first);
    h.model_pose(b.pose);
    {
        const uint32_t zero = 0;
        const ages_ik_frame f = b.frame(&zero, &b.goal_count);
        other.api->ik_solve_range(other.ctx, &f, 0, 1, 0);
    }
    CHECK(memcmp(first, b.pose, sizeof first) == 0);

    state.data[state.size - 3] ^= 0x40;
    CHECK(other.desc->state_load(other.ctx, state.data, state.size) < 0);
    int64_t instances = -1;
    CHECK(other.desc->query(other.ctx, "ik_instances", &instances) == AGES_OK && instances == 0);
}

// Set transform, pole, body mover and stretch limb, one rig each.
void test_other_solvers(const ages_space& space)
{
    const auto run = [&](const ages_rig_solver_desc& solver, uint32_t goal, ages_vec3 offset_cm, auto&& check) {
        Lib lib(space);
        const Space s = lib.space();
        const Humanoid h(s);
        HumanoidRig rig(s, h);
        rig.solver = solver;
        setup(lib, h, rig);
        Instance a(lib, h, kRig);
        const char* bones[kGoalCount] = {"hand_l", "hand_r", "foot_l", "foot_r"};
        const auto target_of = [&](uint32_t g, ages_vec3 cm) {
            return h.model[h.find(bones[g])].t + s.from_components(cm.x, cm.y, cm.z) * s.cm(1.0f);
        };
        const ages_vec3 target = target_of(goal, offset_cm);
        a.goal(goal, target);
        if (solver.kind == AGES_IK_SOLVER_BODY_MOVER) a.goal(goal + 1, target_of(goal + 1, offset_cm));
        a.solve();
        a.check_finite();
        check(a, h, s, target);
    };
    const Space s{space};
    const Humanoid h(s);

    ages_set_transform_settings set = {sizeof set, AGES_SET_TRANSFORM_SETTINGS_VERSION, kLeftHand, h.find("head"),
                                       1.0f, 1.0f, 1.0f, 1};
    run({AGES_IK_SOLVER_SET_TRANSFORM, 1, &set}, kLeftHand, {5, 10, 20},
        [](const Instance& a, const Humanoid&, const Space& sp, ages_vec3 target) {
            CHECK(distance(a.at("head"), target) < sp.cm(0.001f));
        });

    // The left hand goal serves as the pole: put it behind and below the elbow.
    ages_pole_solver_settings pole = {sizeof pole, AGES_POLE_SOLVER_SETTINGS_VERSION, h.find("upperarm_l"),
                                      h.find("hand_l"), kLeftHand, 1.0f};
    run({AGES_IK_SOLVER_POLE, 1, &pole}, kLeftHand, {40, -40, -20},
        [](const Instance& a, const Humanoid& hu, const Space& sp, ages_vec3 target) {
            const ages_vec3 root = a.at("upperarm_l");
            const ages_vec3 line = ages::dmath::normalize(a.at("hand_l") - root);
            const auto off_line = [&](ages_vec3 p) { return (p - root) - line * ages::dmath::dot(p - root, line); };
            CHECK(ages::dmath::dot(ages::dmath::normalize(off_line(a.at("lowerarm_l"))),
                                   ages::dmath::normalize(off_line(target))) > 0.999f);
            CHECK(distance(a.at("hand_l"), hu.model[hu.find("hand_l")].t) < sp.cm(0.001f));
        });

    const ages_goal_influence influences[2] = {{kLeftFoot, 1.0f}, {kRightFoot, 1.0f}};
    ages_body_mover_settings mover = {};
    mover.size = sizeof mover;
    mover.version = AGES_BODY_MOVER_SETTINGS_VERSION;
    mover.start_bone = h.find("pelvis");
    mover.position_alpha = 1.0f;
    mover.rotation_alpha = 1.0f;
    for (int i = 0; i < 3; ++i) {
        mover.position_alpha_positive[i] = mover.position_alpha_negative[i] = 1.0f;
        mover.rotation_axis_alpha[i] = 1.0f;
    }
    mover.goal_count = 2;
    mover.goals = influences;
    run({AGES_IK_SOLVER_BODY_MOVER, 1, &mover}, kLeftFoot, {0, -12, 0},
        [](const Instance& a, const Humanoid& hu, const Space& sp, ages_vec3) {
            const ages_vec3 moved = a.at("pelvis") - hu.model[hu.find("pelvis")].t;
            CHECK(distance(moved, sp.up() * sp.cm(-12.0f)) < sp.cm(0.01f));
        });

    ages_stretch_limb_settings stretch = {};
    stretch.size = sizeof stretch;
    stretch.version = AGES_STRETCH_LIMB_SETTINGS_VERSION;
    stretch.start_bone = h.find("upperarm_l");
    stretch.end_bone = h.find("hand_l");
    stretch.goal = kLeftHand;
    stretch.enable_stretching = 1;
    stretch.max_stretch_distance = -1.0f;
    stretch.stretch_start_percent = 0.95f;
    stretch.rotation_mode = AGES_STRETCH_ROTATE_ORIENT_TO_GOAL;
    stretch.rotate_end_bone_with_goal = 1.0f;
    stretch.iterations = 8;
    stretch.squash_mode = AGES_STRETCH_SQUASH_UNIFORM;
    stretch.squash_strength = s.cm(5.0f);
    for (const float reach : {-30.0f, 40.0f}) {  // past full length, then squashed
        run({AGES_IK_SOLVER_STRETCH_LIMB, 1, &stretch}, kLeftHand, {reach, -10, 5},
            [](const Instance& a, const Humanoid&, const Space& sp, ages_vec3 target) {
                CHECK(distance(a.at("hand_l"), target) < sp.cm(0.1f));
            });
    }
}

// Rig blobs are untrusted: mutate the payload, fix the hash, register and run.
void test_corrupt_rigs(const ages_space& space)
{
    Lib lib(space);
    const Humanoid h(lib.space());
    const HumanoidRig rig(lib.space(), h);
    h.add_to(lib, kSkeleton);
    Blob blob;
    const ages_writer writer = blob.writer();
    CHECK(lib.api->rig_cook(lib.ctx, kSkeleton, &rig.desc, &writer) == AGES_OK);

    uint8_t* copy = static_cast<uint8_t*>(malloc(blob.size));
    uint32_t seed = 12345, accepted = 0;
    for (int round = 0; round < 4000; ++round) {
        memcpy(copy, blob.data, blob.size);
        const int edits = 1 + round % 4;
        for (int e = 0; e < edits; ++e) {
            seed = seed * 1664525u + 1013904223u;
            const uint64_t at = sizeof(ages_asset_header) + seed % (blob.size - sizeof(ages_asset_header));
            seed = seed * 1664525u + 1013904223u;
            copy[at] = uint8_t(seed >> 13);
        }
        ages_asset_header header;
        memcpy(&header, copy, sizeof header);
        header.content_hash = ages::anim::fnv1a64(copy + sizeof header, blob.size - sizeof header);
        memcpy(copy, &header, sizeof header);
        if (lib.api->asset_register(lib.ctx, kRig, copy, blob.size, AGES_ASSET_REG_COPY) != AGES_OK) continue;
        ++accepted;
        ages_ik_instance_desc d = {sizeof d, AGES_IK_INSTANCE_DESC_VERSION, kRig, 0};
        ages_ik_instance handle = {};
        if (lib.api->ik_create(lib.ctx, &d, &handle) == AGES_OK) {
            ages_transform pose[kBones];
            h.model_pose(pose);
            ages_ik_goal goal = {0, 1, AGES_IK_SPACE_ADDITIVE, AGES_IK_SPACE_ADDITIVE, 1.0f, 1.0f,
                                 {1.0f, 2.0f, 3.0f}, 0, {0, 0, 0, 1}};
            const uint32_t zero = 0, one = 1;
            ages_ik_frame f = {};
            f.size = sizeof f;
            f.version = AGES_IK_FRAME_VERSION;
            f.instances = &handle;
            f.instance_count = 1;
            f.poses = pose;
            f.pose_offsets = &zero;
            f.goals = &goal;
            f.goal_offsets = &zero;
            f.goal_counts = &one;
            lib.api->ik_solve_range(lib.ctx, &f, 0, 1, 0);
            CHECK(lib.api->ik_destroy(lib.ctx, handle) == AGES_OK);
        }
        CHECK(lib.api->asset_unregister(lib.ctx, kRig) == AGES_OK);
    }
    free(copy);
    printf("  corrupt rigs: %u of 4000 mutations were still valid\n", accepted);
}

}  // namespace

int main()
{
    const ages_space spaces[] = {space_z_up_lh_cm(), space_y_up_lh_m(), space_y_up_rh_m()};
    for (const ages_space& space : spaces) {
        test_rig_queries(space);
        test_full_body(space);
        test_limb(space);
        test_state_and_overrides(space);
        test_other_solvers(space);
    }
    test_corrupt_rigs(spaces[0]);
    printf("AGES-PASS retarget_ik\n");
    return 0;
}
