// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared helpers for the retarget tests: a library instance and a procedural
// humanoid that can be built in any host space.
#ifndef AGES_RETARGET_TEST_HPP
#define AGES_RETARGET_TEST_HPP

#include <math.h>

#include "ages/ages_retarget.h"
#include "ages/epic/ages_retarget_defs.h"
#include "ages/animcore/asset_blob.hpp"
#include "systems/anim/tests/anim_test.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace rt_test {

using namespace anim_test;
using namespace ages::anim::ops;
using ages::anim::Space;
using ages::anim::Transform;

struct Lib {
    AnimHost host;
    const ages_plugin_desc* desc = nullptr;
    const ages_retarget_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    explicit Lib(const ages_space& space)
    {
        host.space = space;
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc);
        api = static_cast<const ages_retarget_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    }
    ~Lib()
    {
        desc->shutdown(ctx);
        CHECK(host.live == 0);
    }
    Space space() const { return Space(host.space); }
    ages::Host core_host() const { return ages::Host(&host.api); }
    void add(ages_asset_id id, const Blob& blob)
    {
        CHECK(api->asset_register(ctx, id, blob.data, blob.size, AGES_ASSET_REG_COPY) == AGES_OK);
    }
};

/* ---- the humanoid ----------------------------------------------------------- */
struct BoneSpec {
    const char* name;
    int parent;
    float right, up, forward;  // model position of the T pose, cm
};

// clang-format off
inline const BoneSpec kHumanoid[] = {
    {"root", -1, 0, 0, 0},
    {"pelvis", 0, 0, 95, 0},
    {"spine_01", 1, 0, 105, 0},
    {"spine_02", 2, 0, 118, 0},
    {"spine_03", 3, 0, 131, 0},
    {"neck", 4, 0, 148, 0},
    {"head", 5, 0, 158, 0},
    {"clavicle_l", 4, -3, 143, 0},
    {"upperarm_l", 7, -18, 143, 0},
    {"lowerarm_l", 8, -46, 143, -2},
    {"hand_l", 9, -71, 143, 0},
    {"clavicle_r", 4, 3, 143, 0},
    {"upperarm_r", 11, 18, 143, 0},
    {"lowerarm_r", 12, 46, 143, -2},
    {"hand_r", 13, 71, 143, 0},
    {"thigh_l", 1, -10, 92, 0},
    {"calf_l", 15, -10, 50, 2},
    {"foot_l", 16, -10, 9, 0},
    {"ball_l", 17, -10, 2, 12},
    {"thigh_r", 1, 10, 92, 0},
    {"calf_r", 19, 10, 50, 2},
    {"foot_r", 20, 10, 9, 0},
    {"ball_r", 21, 10, 2, 12},
    {"thumb_01_l", 10, -74, 142, 3},
    {"thumb_02_l", 23, -77, 141, 5},
    {"index_01_l", 10, -80, 143, 2},
    {"index_02_l", 25, -84, 143, 2},
    {"thumb_01_r", 14, 74, 142, 3},
    {"thumb_02_r", 27, 77, 141, 5},
    {"index_01_r", 14, 80, 143, 2},
    {"index_02_r", 29, 84, 143, 2},
};
// clang-format on
constexpr uint32_t kBones = sizeof(kHumanoid) / sizeof(kHumanoid[0]);

struct Humanoid {
    uint32_t count = kBones;
    int32_t parents[kBones];
    char names[kBones][40];
    const char* name_ptrs[kBones];
    Transform local[kBones];
    Transform model[kBones];
    ages_transform ref_local[kBones];

    // arm_down: radians the arms hang below the T pose (an A pose).
    explicit Humanoid(const Space& space, float scale = 1.0f, float arm_down = 0.0f, const char* prefix = "")
    {
        ages_vec3 position[kBones];
        ages_quat rotation[kBones];
        for (uint32_t i = 0; i < kBones; ++i) {
            const BoneSpec& b = kHumanoid[i];
            parents[i] = b.parent;
            snprintf(names[i], sizeof names[i], "%s%s", prefix, b.name);
            name_ptrs[i] = names[i];
            position[i] = space.from_components(b.right, b.up, b.forward) * space.cm(scale);
            rotation[i] = ages::dmath::quat_identity();
        }
        if (arm_down != 0.0f) {
            const int arms[2] = {8, 12};  // upperarm_l, upperarm_r
            for (const int arm : arms) {
                const float side = arm == 8 ? -1.0f : 1.0f;
                const ages_vec3 out = space.right() * side;
                const ages_vec3 down = out * cosf(arm_down) - space.up() * sinf(arm_down);
                const ages_quat q = ages::anim::quat_from_to(out, down);
                const ages_vec3 pivot = position[arm];
                for (uint32_t i = uint32_t(arm); i < kBones; ++i) {
                    int p = int(i);
                    while (p > arm) p = parents[p];
                    if (p != arm) continue;
                    position[i] = pivot + q * (position[i] - pivot);
                    rotation[i] = q;
                }
            }
        }
        for (uint32_t i = 0; i < kBones; ++i) {
            model[i] = Transform(rotation[i], position[i]);
            local[i] = parents[i] < 0 ? model[i] : model[i].relative_to(model[parents[i]]);
            ref_local[i] = local[i].to_ages();
        }
    }
    int32_t find(const char* name) const
    {
        for (uint32_t i = 0; i < kBones; ++i) {
            const size_t n = strlen(names[i]), m = strlen(name);
            if (n >= m && strcmp(names[i] + n - m, name) == 0) return int32_t(i);
        }
        CHECK(false);
        return -1;
    }
    void model_pose(ages_transform* out) const
    {
        for (uint32_t i = 0; i < kBones; ++i) out[i] = model[i].to_ages();
    }
    void add_to(Lib& lib, ages_asset_id id) const
    {
        ages_skeleton_desc d = {};
        d.size = sizeof d;
        d.version = AGES_SKELETON_DESC_VERSION;
        d.bone_count = count;
        d.parents = parents;
        d.names = const_cast<const char**>(name_ptrs);
        d.ref_local = ref_local;
        Blob blob;
        const ages_writer writer = blob.writer();
        CHECK(ages::anim::skeleton_encode(lib.core_host(), d, &writer) == AGES_OK);
        lib.add(id, blob);
    }
};

/* ---- rig building ----------------------------------------------------------- */
enum GoalIndex { kLeftHand, kRightHand, kLeftFoot, kRightFoot, kGoalCount };

struct HumanoidRig {
    ages_rig_goal_desc goals[kGoalCount];
    ages_rig_chain_desc chains[7];
    ages_fbik_goal_settings fbik_goals[kGoalCount];
    ages_fbik_bone_settings fbik_bones[4];  // knees and elbows: preferred angles
    ages_fbik_settings fbik;
    ages_rig_solver_desc solver;
    ages_rig_desc desc;

    HumanoidRig(const Space& space, const Humanoid& h)
    {
        goals[kLeftHand] = {"LeftHandGoal", h.find("hand_l"), 0};
        goals[kRightHand] = {"RightHandGoal", h.find("hand_r"), 0};
        goals[kLeftFoot] = {"LeftFootGoal", h.find("foot_l"), 0};
        goals[kRightFoot] = {"RightFootGoal", h.find("foot_r"), 0};
        chains[0] = {"Spine", h.find("spine_01"), h.find("spine_03"), nullptr};
        chains[1] = {"Neck", h.find("neck"), h.find("head"), nullptr};
        chains[2] = {"LeftArm", h.find("upperarm_l"), h.find("hand_l"), "LeftHandGoal"};
        chains[3] = {"RightArm", h.find("upperarm_r"), h.find("hand_r"), "RightHandGoal"};
        chains[4] = {"LeftLeg", h.find("thigh_l"), h.find("foot_l"), "LeftFootGoal"};
        chains[5] = {"RightLeg", h.find("thigh_r"), h.find("foot_r"), "RightFootGoal"};
        chains[6] = {"LeftClavicle", h.find("clavicle_l"), h.find("clavicle_l"), nullptr};
        memset(&fbik, 0, sizeof fbik);
        fbik.size = sizeof fbik;
        fbik.version = AGES_FBIK_SETTINGS_VERSION;
        fbik.root_bone = h.find("pelvis");
        fbik.iterations = 20;
        fbik.mass_multiplier = 1.0f;
        fbik.prepull_position_alpha = 1.0f;
        for (int i = 0; i < 3; ++i) {
            fbik.prepull_rotation_axis_alpha[i] = 1.0f;
            fbik.prepull_position_axis_alpha[i] = 1.0f;
        }
        fbik.pull_chain_alpha = 1.0f;
        fbik.max_angle = Space::deg(30.0f);
        fbik.over_relaxation = 1.3f;
        for (uint32_t i = 0; i < kGoalCount; ++i) fbik_goals[i] = {i, 0, 1.0f, 1.0f, 1.0f, 0};
        fbik.goal_count = kGoalCount;
        fbik.goals = fbik_goals;
        // As a humanoid rig is normally set up: knees bend back, elbows forward.
        const ages_vec3 right = space.right(), forward = space.forward(), down = space.up() * -1.0f;
        fbik_bones[0] = bend(h.find("calf_l"), down, forward * -1.0f);
        fbik_bones[1] = bend(h.find("calf_r"), down, forward * -1.0f);
        fbik_bones[2] = bend(h.find("lowerarm_l"), right * -1.0f, forward);
        fbik_bones[3] = bend(h.find("lowerarm_r"), right, forward);
        fbik.bones = fbik_bones;
        fbik.bone_count = 4;
        solver = {AGES_IK_SOLVER_FULL_BODY, 1, &fbik};
        memset(&desc, 0, sizeof desc);
        desc.size = sizeof desc;
        desc.version = AGES_RIG_DESC_VERSION;
        desc.goals = goals;
        desc.goal_count = kGoalCount;
        desc.chains = chains;
        desc.chain_count = 7;
        desc.solvers = &solver;
        desc.solver_count = 1;
        desc.retarget_root = h.find("pelvis");
    }
    // A 90 degree preferred bend turning `from` toward `to` (bind rotations are identity).
    static ages_fbik_bone_settings bend(int32_t bone, ages_vec3 from, ages_vec3 to)
    {
        ages_fbik_bone_settings b = {};
        b.bone = bone;
        b.use_preferred_angles = 1;
        const ages_vec3 axis =
            ages::dmath::normalize(ages::anim::quat_to_rotation_vector(ages::anim::quat_from_to(from, to)));
        const ages_vec3 angles = axis * Space::deg(90.0f);
        // euler_bone_local order: positive x and y are left-handed, z right-handed.
        b.preferred_angles[0] = -angles.x;
        b.preferred_angles[1] = -angles.y;
        b.preferred_angles[2] = angles.z;
        return b;
    }
    void add_to(Lib& lib, ages_asset_id id, ages_asset_id skeleton) const
    {
        Blob blob;
        const ages_writer writer = blob.writer();
        CHECK(lib.api->rig_cook(lib.ctx, skeleton, &desc, &writer) == AGES_OK);
        lib.add(id, blob);
    }
};

// An IK instance with its pose and goals.
struct Instance {
    Lib& lib;
    const Humanoid& h;
    ages_ik_instance handle = {};
    ages_transform pose[kBones];
    ages_ik_goal goals[kGoalCount];
    uint32_t goal_count = 0;

    Instance(Lib& l, const Humanoid& humanoid, ages_asset_id rig) : lib(l), h(humanoid)
    {
        ages_ik_instance_desc d = {sizeof d, AGES_IK_INSTANCE_DESC_VERSION, rig, 7};
        CHECK(lib.api->ik_create(lib.ctx, &d, &handle) == AGES_OK);
        h.model_pose(pose);
    }
    void goal(uint32_t index, ages_vec3 position)
    {
        ages_ik_goal g = {};
        g.goal = index;
        g.enabled = 1;
        g.position_space = AGES_IK_SPACE_MODEL;
        g.rotation_space = AGES_IK_SPACE_ADDITIVE;
        g.position_alpha = 1.0f;
        g.position = position;
        g.rotation = ages::dmath::quat_identity();
        goals[goal_count++] = g;
    }
    ages_ik_frame frame(const uint32_t* offset, const uint32_t* count)
    {
        static const uint32_t zero = 0;
        ages_ik_frame f = {};
        f.size = sizeof f;
        f.version = AGES_IK_FRAME_VERSION;
        f.instances = &handle;
        f.instance_count = 1;
        f.poses = pose;
        f.pose_offsets = &zero;
        f.goals = goals;
        f.goal_offsets = offset;
        f.goal_counts = count;
        return f;
    }
    void solve()
    {
        const uint32_t zero = 0;
        const ages_ik_frame f = frame(&zero, &goal_count);
        lib.api->ik_solve_range(lib.ctx, &f, 0, 1, 0);
    }
    ages_vec3 at(const char* bone) const { return pose[h.find(bone)].pos; }
    void check_finite() const
    {
        for (uint32_t i = 0; i < kBones; ++i) {
            const ages_transform& t = pose[i];
            CHECK(isfinite(t.rot.x) && isfinite(t.rot.y) && isfinite(t.rot.z) && isfinite(t.rot.w));
            CHECK(isfinite(t.pos.x) && isfinite(t.pos.y) && isfinite(t.pos.z));
        }
    }
};

inline float distance(ages_vec3 a, ages_vec3 b) { return ages::dmath::length(a - b); }

}  // namespace rt_test

#endif
