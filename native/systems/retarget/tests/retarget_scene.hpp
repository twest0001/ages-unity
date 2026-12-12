// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The scene the retarget tests share: an op stack, procedural poses and a frame.
#ifndef AGES_RETARGET_SCENE_HPP
#define AGES_RETARGET_SCENE_HPP

#include <initializer_list>

#include "tests/retarget_test.hpp"

namespace rt_test {

constexpr ages_asset_id kSourceSkeleton = 1, kTargetSkeleton = 2, kSourceRig = 3, kTargetRig = 4,
                        kRetargeter = 5;
constexpr uint32_t kSpeedCurve = 11, kRemappedCurve = 12;
constexpr int32_t kRunIkIndex = 2;  // the Run IK op in a Stack
const char* const kChainNames[7] = {"Spine", "Neck", "LeftArm", "RightArm", "LeftLeg", "RightLeg", "LeftClavicle"};

/* ---- the op stack ------------------------------------------------------------ */
struct Stack {
    ages_rt_pelvis_motion_settings pelvis = {};
    ages_rt_fk_chains_settings fk = {};
    ages_rt_run_ik_settings run_ik = {};
    ages_rt_ik_chains_settings ik = {};
    ages_rt_root_motion_settings root = {};
    ages_rt_curve_remap_settings curves = {};
    ages_rt_curve_pair pair = {kSpeedCurve, kRemappedCurve};
    ages_retarget_op_desc ops[24];
    char extra_names[24][12];
    ages_retarget_chain_map map[7];
    ages_retargeter_desc desc = {};

    Stack(const Humanoid& source, const Humanoid& target)
    {
        const ages_quat identity = ages::dmath::quat_identity();
        pelvis.size = sizeof pelvis;
        pelvis.version = 1;
        pelvis.source_pelvis = source.find("pelvis");
        pelvis.target_pelvis = target.find("pelvis");
        pelvis.ground_falloff_height_percent = 0.9f;
        pelvis.rotation_alpha = 1.0f;
        pelvis.rotation_offset_local = identity;
        pelvis.rotation_offset_global = identity;
        pelvis.translation_alpha = 1.0f;
        for (float& w : pelvis.blend_to_source_weights) w = 1.0f;
        pelvis.scale_horizontal = pelvis.scale_vertical = 1.0f;
        pelvis.affect_ik_horizontal = 1.0f;
        fk.size = sizeof fk;
        fk.version = 1;
        run_ik.size = sizeof run_ik;
        run_ik.version = 1;
        ik.size = sizeof ik;
        ik.version = 1;
        root.size = sizeof root;
        root.version = 1;
        root.target_pelvis = target.find("pelvis");
        root.global_offset.rot = identity;
        root.global_offset.scale = {1.0f, 1.0f, 1.0f};
        root.maintain_offset_from_pelvis = 1;
        root.propagate_to_non_retargeted_children = 1;
        curves.size = sizeof curves;
        curves.version = 1;
        curves.copy_all_source_curves = 1;
        curves.remap_curves = 1;
        curves.pairs = &pair;
        curves.pair_count = 1;
        ops[0] = {AGES_RETARGET_OP_PELVIS_MOTION, 1, -1, 0, "Pelvis", &pelvis};
        ops[1] = {AGES_RETARGET_OP_FK_CHAINS, 1, -1, 0, "FK", &fk};
        ops[2] = {AGES_RETARGET_OP_RUN_IK, 1, -1, 2, "RunIK", &run_ik};
        ops[3] = {AGES_RETARGET_OP_IK_CHAINS, 1, 2, 0, "IK", &ik};
        ops[4] = {AGES_RETARGET_OP_ROOT_MOTION, 1, -1, 0, "Root", &root};
        ops[5] = {AGES_RETARGET_OP_CURVE_REMAP, 1, -1, 0, "Curves", &curves};
        for (int i = 0; i < 7; ++i) map[i] = {kChainNames[i], kChainNames[i]};
        desc.size = sizeof desc;
        desc.version = AGES_RETARGETER_DESC_VERSION;
        desc.source_rig = kSourceRig;
        desc.target_rig = kTargetRig;
        desc.chain_map = map;
        desc.chain_map_count = 7;
        desc.ops = ops;
        desc.op_count = 6;
    }
    // Appends an op; goal ops pass the Run IK op's index (2) as parent.
    void add(int32_t kind, int32_t parent, const void* settings)
    {
        CHECK(desc.op_count < 24);
        // Op names are unique within a retargeter.
        snprintf(extra_names[desc.op_count], sizeof extra_names[0], "Extra%u", desc.op_count);
        ops[desc.op_count] = {kind, 1, parent, 0, extra_names[desc.op_count], settings};
        ++desc.op_count;
    }
    void cook(Lib& lib, Blob& blob) const
    {
        const ages_writer writer = blob.writer();
        CHECK(lib.api->retargeter_cook(lib.ctx, &desc, &writer) == AGES_OK);
    }
};

inline void add_rigs(Lib& lib, const Humanoid& source, const Humanoid& target)
{
    source.add_to(lib, kSourceSkeleton);
    target.add_to(lib, kTargetSkeleton);
    HumanoidRig(lib.space(), source).add_to(lib, kSourceRig, kSourceSkeleton);
    HumanoidRig(lib.space(), target).add_to(lib, kTargetRig, kTargetSkeleton);
}

// A source and a target whose chains are named differently: the map comes from
// chain_auto_map, and the target's retarget pose lowers its arms 45 degrees to
// match an A-pose source.
inline void setup_auto_mapped(Lib& lib, const Humanoid& source, const Humanoid& target)
{
    const Space s = lib.space();
    source.add_to(lib, kSourceSkeleton);
    target.add_to(lib, kTargetSkeleton);
    HumanoidRig(s, source).add_to(lib, kSourceRig, kSourceSkeleton);
    HumanoidRig renamed(s, target);
    const char* const names[7] = {"spine",       "Neck_FK",     "Left_Arm",     "Right_Arm",
                                  "Left_Leg_IK", "RightLeg_01", "left_clavicle"};
    for (int i = 0; i < 7; ++i) renamed.chains[i].name = names[i];
    renamed.add_to(lib, kTargetRig, kTargetSkeleton);

    ages_chain_pair pairs[7];
    uint32_t count = 0;
    CHECK(lib.api->chain_auto_map(lib.ctx, kSourceRig, kTargetRig, AGES_CHAIN_MAP_FUZZY, pairs, 7, &count) ==
          AGES_OK);
    CHECK(count == 7);
    ages_retarget_chain_map map[7];
    for (int i = 0; i < 7; ++i) {
        CHECK(pairs[i].target_chain == i && pairs[i].source_chain == i);
        map[i] = {names[i], kChainNames[i]};
    }

    Stack stack(source, target);
    stack.desc.chain_map = map;
    ages_quat offsets[kBones];
    for (uint32_t i = 0; i < kBones; ++i) offsets[i] = ages::dmath::quat_identity();
    for (const char* arm : {"upperarm_l", "upperarm_r"}) {
        const int32_t bone = target.find(arm);
        const ages_vec3 out = s.right() * (arm[9] == 'l' ? -1.0f : 1.0f);
        const ages_vec3 down = out * cosf(Space::deg(45.0f)) - s.up() * sinf(Space::deg(45.0f));
        offsets[bone] = ages::anim::quat_from_to(out, down);
    }
    const ages_retarget_pose_desc pose = {"APose", offsets, {0, 0, 0}, kBones};
    stack.desc.target_poses = &pose;
    stack.desc.target_pose_count = 1;
    Blob blob;
    stack.cook(lib, blob);
    lib.add(kRetargeter, blob);
}

/* ---- poses ------------------------------------------------------------------- */
// A pose made by turning bones in model space. A turned bone's children follow it
// unless they are turned too.
struct Motion {
    const Humanoid& h;
    ages_quat turn[kBones];
    bool set[kBones] = {};
    ages_vec3 pelvis = {0, 0, 0};
    ages_vec3 root = {0, 0, 0};

    explicit Motion(const Humanoid& humanoid) : h(humanoid) {}
    void rotate(const char* bone, ages_vec3 from, ages_vec3 to)
    {
        const int32_t b = h.find(bone);
        turn[b] = ages::anim::quat_from_to(from, to);
        set[b] = true;
    }
    void build(ages_transform* out) const
    {
        ages_quat d[kBones];
        ages_vec3 position[kBones];
        for (uint32_t b = 0; b < kBones; ++b) {
            const int p = h.parents[b];
            d[b] = set[b] ? turn[b] : (p < 0 ? ages::dmath::quat_identity() : d[p]);
            position[b] = p < 0 ? h.model[b].t + root : position[p] + d[p] * (h.model[b].t - h.model[p].t);
            if (int32_t(b) == h.find("pelvis")) position[b] = position[b] + pelvis;
            out[b] = Transform(d[b] * h.model[b].q, position[b]).to_ages();
        }
    }
};

// A walking-like pose: bent legs with the feet staying at their rest height, a
// bent spine, one arm forward and one up, the whole character moved forward.
// Only chain bones, the pelvis and the root move, which is what a retarget between
// identical rigs can reproduce.
inline void walk_pose(const Space& s, const Humanoid& h, float phase, ages_transform* out)
{
    Motion m(h);
    const float bend = 0.25f + 0.15f * sinf(phase);
    const ages_vec3 down = s.up() * -1.0f, forward = s.forward(), up = s.up();
    for (const char* side : {"_l", "_r"}) {
        char thigh[16], calf[16], foot[16];
        snprintf(thigh, sizeof thigh, "thigh%s", side);
        snprintf(calf, sizeof calf, "calf%s", side);
        snprintf(foot, sizeof foot, "foot%s", side);
        m.rotate(thigh, down, down * cosf(bend) + forward * sinf(bend));
        m.rotate(calf, down, down * cosf(bend) - forward * sinf(bend));
        m.rotate(foot, down, down);
    }
    m.rotate("spine_02", up, up * cosf(0.2f) + forward * sinf(0.2f));
    const ages_vec3 left = s.right() * -1.0f, right = s.right();
    m.rotate("upperarm_l", left, left * cosf(0.5f) + forward * sinf(0.5f));
    m.rotate("lowerarm_l", left, left * cosf(1.1f) + forward * sinf(1.1f));
    m.rotate("upperarm_r", right, right * cosf(0.3f) + up * sinf(0.3f));
    m.rotate("lowerarm_r", right, right * cosf(0.3f) + up * sinf(0.3f));

    // Drop the pelvis so the feet stay where they were.
    ages_transform probe[kBones];
    m.build(probe);
    const int32_t foot = h.find("foot_l");
    m.pelvis = s.up() * (s.vertical(h.model[foot].t) - s.vertical(probe[foot].pos));
    m.root = forward * s.cm(40.0f);
    m.build(out);
}

struct Run {
    Lib& lib;
    uint32_t count;
    ages_retarget_instance handles[2] = {};
    ages_transform source[2 * kBones];
    ages_transform target[2 * kBones];
    ages_curve_value source_curves[2];
    ages_curve_value target_curves[2 * 8];
    uint32_t target_curve_counts[2] = {};
    uint32_t offsets[2] = {0, kBones};
    uint32_t curve_offsets[2] = {0, 0};
    uint32_t curve_counts[2] = {2, 2};
    uint32_t target_curve_offsets[2] = {0, 8};

    Run(Lib& l, uint32_t instances, bool create = true) : lib(l), count(instances)
    {
        if (create) create_instances();
        source_curves[0] = {kSpeedCurve, 3.5f};
        source_curves[1] = {99, 1.0f};
        memset(target, 0, sizeof target);
    }
    void create_instances()
    {
        for (uint32_t i = 0; i < count; ++i) {
            ages_retarget_instance_desc d = {sizeof d, AGES_RETARGET_INSTANCE_DESC_VERSION, kRetargeter, 0, 0, i};
            CHECK(lib.api->retarget_create(lib.ctx, &d, &handles[i]) == AGES_OK);
        }
    }
    void run(uint32_t flags = 0)
    {
        ages_retarget_frame f = {};
        f.size = sizeof f;
        f.version = AGES_RETARGET_FRAME_VERSION;
        f.dt = 1.0f / 60.0f;
        f.flags = flags;
        f.instances = handles;
        f.instance_count = count;
        f.source_poses = source;
        f.source_offsets = offsets;
        f.source_curves = source_curves;
        f.source_curve_offsets = curve_offsets;
        f.source_curve_counts = curve_counts;
        f.target_poses = target;
        f.target_offsets = offsets;
        f.target_curves = target_curves;
        f.target_curve_offsets = target_curve_offsets;
        f.target_curve_counts = target_curve_counts;
        f.max_target_curves = 8;
        lib.api->retarget_run_range(lib.ctx, &f, 0, count, 0);
    }
};

inline float angle_between_deg(ages_vec3 a, ages_vec3 b)
{
    const float c = ages::dmath::dot(ages::dmath::normalize(a), ages::dmath::normalize(b));
    return acosf(c > 1.0f ? 1.0f : c < -1.0f ? -1.0f : c) * 57.29578f;
}

struct Scene {
    Lib lib;
    const Space s;
    const Humanoid a, b;
    Stack stack;
    Run run;

    Scene(const ages_space& space, float target_scale = 1.0f)
        : lib(space), s(lib.space()), a(s), b(s, target_scale), stack(a, b), run(lib, 1, false)
    {
        stack.ops[kRunIkIndex].lod_threshold = 0;
    }
    void start()
    {
        add_rigs(lib, a, b);
        Blob blob;
        stack.cook(lib, blob);
        lib.add(kRetargeter, blob);
        run.create_instances();
        walk_pose(s, a, 0.0f, run.source);
    }
    void frame(uint32_t flags = 0) { run.run(flags); }
    ages_vec3 at(const char* bone) const { return run.target[b.find(bone)].pos; }
    ages_quat rotation(const char* bone) const { return run.target[b.find(bone)].rot; }
    float cm(ages_vec3 from, ages_vec3 to) const { return distance(from, to) / s.cm(1.0f); }
    float height_cm(const char* bone) const { return s.vertical(at(bone)) / s.cm(1.0f); }
    // Moves the whole source pose.
    void shift(ages_vec3 by)
    {
        for (uint32_t i = 0; i < kBones; ++i) run.source[i].pos = run.source[i].pos + by;
    }
};

/* ---- every stateful op together ---------------------------------------------- */
struct Everything {
    ages_rt_floor_toe toe[2];
    ages_rt_floor_chain floor_chains[2] = {};
    ages_rt_floor_constraint_settings floor;
    ages_rt_speed_plant_chain plant_chain = {"LeftLeg", 1.0f, kSpeedCurve};
    ages_rt_speed_planting_settings plant = {};
    ages_rt_stride_warping_settings stride = {};
    ages_rt_stretch_chain stretch_chain = {"LeftArm", 1, 0.5f, 1.1f, 0};
    ages_rt_stretch_chain_settings stretch;
    ages_rt_pole_chain pole_chain = {"RightArm", 1, 1.0f, 0.2f, 1};
    ages_rt_align_pole_settings pole;
    int32_t filtered[2];
    ages_rt_filter_bone_settings filter;

    void add(Stack& stack, const Space& s, const Humanoid& target)
    {
        const char* const legs[2] = {"LeftLeg", "RightLeg"};
        const char* const balls[2] = {"ball_l", "ball_r"};
        for (int i = 0; i < 2; ++i) {
            toe[i] = {target.find(balls[i]), s.cm(4.0f), 0.1f, 0.0f};
            ages_rt_floor_chain& c = floor_chains[i];
            c.target_chain = legs[i];
            c.enabled = c.use_foot = c.use_toes = 1;
            c.alpha = c.toes_alpha = 1.0f;
            c.foot_medial_offset = c.foot_lateral_offset = c.foot_heel_offset = c.foot_toe_offset = s.cm(10.0f);
            c.toes_responsiveness = 0.02f;
            c.toes_cutoff_frequency = 8.0f;
            c.toes_velocity_cutoff_frequency = 1.0f;
            c.toe_count = 1;
            c.toes = &toe[i];
        }
        floor = {sizeof floor, 1, floor_chains, 2, 1.0f, s.cm(8.0f), s.cm(20.0f)};
        plant.size = sizeof plant;
        plant.version = 1;
        plant.chains = &plant_chain;
        plant.chain_count = 1;
        plant.alpha = 1.0f;
        plant.speed_threshold = s.cm(15.0f);
        plant.spring_strength = 3.0f;
        stride.size = sizeof stride;
        stride.version = 1;
        stride.alpha = 1.0f;
        stride.direction_source = AGES_RT_WARP_DIR_CHAIN;
        stride.direction_chain = "Spine";
        stride.warp_forwards = 1.2f;
        stride.warp_splay = 1.1f;
        stride.sideways_offset = s.cm(2.0f);
        stretch = {sizeof stretch, 1, &stretch_chain, 1, 0};
        pole = {sizeof pole, 1, &pole_chain, 1, 1.0f};
        filtered[0] = target.find("head");
        filtered[1] = target.find("hand_l");
        filter = {sizeof filter, 1, filtered, 2, 1.0f, 0.5f, 1.5f, 20.0f, 1};
        stack.add(AGES_RETARGET_OP_STRIDE_WARPING, kRunIkIndex, &stride);
        stack.add(AGES_RETARGET_OP_SPEED_PLANTING, kRunIkIndex, &plant);
        stack.add(AGES_RETARGET_OP_FLOOR_CONSTRAINT, kRunIkIndex, &floor);
        stack.add(AGES_RETARGET_OP_STRETCH_CHAIN, -1, &stretch);
        stack.add(AGES_RETARGET_OP_ALIGN_POLE, -1, &pole);
        stack.add(AGES_RETARGET_OP_FILTER_BONE, -1, &filter);
    }
};

inline void everything_frame(Scene& scene, int frame)
{
    walk_pose(scene.s, scene.a, float(frame) * 0.7f, scene.run.source);
    scene.run.source_curves[0].value = frame % 3 == 0 ? 0.0f : scene.s.cm(50.0f);
    scene.frame();
}

}  // namespace rt_test

#endif
