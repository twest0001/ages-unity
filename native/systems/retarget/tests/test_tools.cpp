// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The editor and offline entry points: rig auto-creation, chain auto-mapping,
// retarget pose alignment and clip baking.
#include "ages/animcore/clip.hpp"
#include "epic/tools/characterizer.hpp"
#include "tests/retarget_scene.hpp"

using namespace rt_test;

namespace {

constexpr ages_asset_id kSourceClip = 20, kRenamedRig = 21, kAutoRig = 22, kPatternSkeleton = 23;

ages_rig_auto_result auto_result()
{
    ages_rig_auto_result r = {};
    r.size = sizeof r;
    r.version = AGES_RIG_AUTO_RESULT_VERSION;
    return r;
}

bool has_bone(const ages::retarget::SkeletonTemplate& t, const char* name)
{
    for (uint32_t b = 0; b < t.bone_count; ++b)
        if (strcmp(t.bones[b], name) == 0) return true;
    return false;
}

bool same_hierarchy(const ages::retarget::SkeletonTemplate& a, const ages::retarget::SkeletonTemplate& b)
{
    if (a.bone_count != b.bone_count) return false;
    for (uint32_t i = 0; i < a.bone_count; ++i)
        if (!has_bone(b, a.bones[i])) return false;
    return true;
}

// Every built-in template must recognise its own hierarchy, also with a prefix
// on every name.
void test_rig_templates(const ages_space& space)
{
    using ages::retarget::kSkeletonTemplateCount;
    using ages::retarget::kSkeletonTemplates;
    float lowest = 1.0f;
    for (uint32_t t = 0; t < kSkeletonTemplateCount; ++t) {
        const ages::retarget::SkeletonTemplate& pattern = kSkeletonTemplates[t];
        CHECK(pattern.bone_count <= 128);
        for (const char* prefix : {"", "actor_7:"}) {
            Lib lib(space);
            char names[128][64];
            const char* name_ptrs[128];
            int32_t parents[128];
            ages_transform ref[128];
            for (uint32_t b = 0; b < pattern.bone_count; ++b) {
                snprintf(names[b], sizeof names[b], "%s%s", prefix, pattern.bones[b]);
                name_ptrs[b] = names[b];
                parents[b] = pattern.parents[b];
                ref[b] = Transform().to_ages();
            }
            ages_skeleton_desc d = {};
            d.size = sizeof d;
            d.version = AGES_SKELETON_DESC_VERSION;
            d.bone_count = pattern.bone_count;
            d.parents = parents;
            d.names = name_ptrs;
            d.ref_local = ref;
            Blob skeleton;
            const ages_writer skeleton_writer = skeleton.writer();
            CHECK(ages::anim::skeleton_encode(lib.core_host(), d, &skeleton_writer) == AGES_OK);
            lib.add(kPatternSkeleton, skeleton);

            ages_rig_auto_result result = auto_result();
            Blob rig;
            const ages_writer writer = rig.writer();
            const ages_result made = lib.api->rig_auto_create(lib.ctx, kPatternSkeleton, &result, &writer);
            if (made != AGES_OK || result.score < 0.9f)
                printf("  template '%s': result %d, matched '%s' at %.3f\n", pattern.id, int(made),
                       result.template_name, double(result.score));
            CHECK(made == AGES_OK);
            // Two conventions share one hierarchy; the first listed wins.
            CHECK(same_hierarchy(pattern, kSkeletonTemplates[result.template_index]));
            CHECK(result.score >= 0.9f && result.missing_bone_count == 0);
            // Chains naming a bone the template's own list lacks are dropped (the
            // quadruped's tail end and the amphibian's carpals in the original).
            uint32_t complete = 0;
            for (uint32_t c = 0; c < pattern.chain_count; ++c)
                complete += has_bone(pattern, pattern.chains[c].start) && has_bone(pattern, pattern.chains[c].end);
            CHECK(result.chain_count == complete);
            lowest = ages::anim::minf(lowest, result.score);
            lib.add(kAutoRig, rig);
            uint32_t goals = 0, chains = 0, solvers = 0;
            CHECK(lib.api->rig_counts(lib.ctx, kAutoRig, &goals, &chains, &solvers) == AGES_OK);
            CHECK(goals == result.goal_count && chains == result.chain_count);
            CHECK(solvers == (goals ? 1u : 0u));
        }
    }
    printf("  %u templates matched their own hierarchy, lowest score %.3f\n", kSkeletonTemplateCount,
           double(lowest));
}

// The generated rig drives the full-body solver: goals are reached and knees and
// elbows bend the natural way.
void test_rig_auto_create(const ages_space& space)
{
    Lib lib(space);
    const Space s = lib.space();
    const Humanoid h(s, 1.0f, 0.0f, "npc_");
    h.add_to(lib, kSourceSkeleton);
    const auto create = lib.api->rig_auto_create;

    ages_rig_auto_result result = auto_result();
    Blob rig;
    const ages_writer writer = rig.writer();
    CHECK(create(lib.ctx, kSourceSkeleton, &result, &writer) == AGES_OK);
    lib.add(kAutoRig, rig);
    printf("  test humanoid: '%s' score %.3f, %u chains, %u goals\n", result.template_name, double(result.score),
           result.chain_count, result.goal_count);
    CHECK(result.goal_count == 4);

    {
        Instance a(lib, h, kAutoRig);
        const char* const goal_names[4] = {"LeftFootIK", "RightFootIK", "LeftHandIK", "RightHandIK"};
        const char* const goal_bones[4] = {"foot_l", "foot_r", "hand_l", "hand_r"};
        const ages_vec3 lift = s.up() * s.cm(30.0f) + s.forward() * s.cm(10.0f);
        const ages_vec3 chest = s.from_components(-s.cm(20.0f), s.cm(125.0f), s.cm(35.0f));
        for (int i = 0; i < 4; ++i) {
            int32_t index = -1;
            CHECK(lib.api->rig_find(lib.ctx, kAutoRig, 0, ages_name_id(goal_names[i]), &index) == AGES_OK);
            ages_vec3 position = a.at(goal_bones[i]);
            if (i == 0) position = position + lift;
            if (i == 2) position = chest;
            a.goal(uint32_t(index), position);
        }
        const ages_vec3 foot_goal = a.goals[0].position;
        a.solve();
        a.check_finite();
        const float foot_error = distance(a.at("foot_l"), foot_goal), hand_error = distance(a.at("hand_l"), chest);
        // How far the middle joint is in front of the straight line between the ends.
        const auto ahead = [&](const char* top, const char* middle, const char* bottom) {
            const ages_vec3 along = ages::dmath::normalize(a.at(bottom) - a.at(top));
            const ages_vec3 offset = a.at(middle) - a.at(top);
            return ages::dmath::dot(offset - along * ages::dmath::dot(offset, along), s.forward()) / s.cm(1.0f);
        };
        const float knee = ahead("thigh_l", "calf_l", "foot_l"), elbow = ahead("upperarm_l", "lowerarm_l", "hand_l");
        printf("  auto rig: foot %.3f cm, hand %.3f cm from goal; knee %.2f cm ahead, elbow %.2f cm\n",
               double(foot_error / s.cm(1.0f)), double(hand_error / s.cm(1.0f)), double(knee), double(elbow));
        CHECK(foot_error < s.cm(1.0f) && hand_error < s.cm(1.0f));
        CHECK(knee > 5.0f && elbow < -2.0f);
        CHECK(lib.api->ik_destroy(lib.ctx, a.handle) == AGES_OK);
    }

    // Arguments, and a skeleton no template resembles.
    result.size = 8;
    CHECK(create(lib.ctx, kSourceSkeleton, &result, &writer) == AGES_ERR_INVALID_ARG);
    result = auto_result();
    CHECK(create(lib.ctx, 999, &result, &writer) == AGES_ERR_NOT_FOUND);
    const int32_t parents[3] = {-1, 0, 1};
    const char* names[3] = {"alpha", "beta", "gamma"};
    const ages_transform ref[3] = {Transform().to_ages(), Transform().to_ages(), Transform().to_ages()};
    ages_skeleton_desc d = {};
    d.size = sizeof d;
    d.version = AGES_SKELETON_DESC_VERSION;
    d.bone_count = 3;
    d.parents = parents;
    d.names = names;
    d.ref_local = ref;
    Blob skeleton;
    const ages_writer skeleton_writer = skeleton.writer();
    CHECK(ages::anim::skeleton_encode(lib.core_host(), d, &skeleton_writer) == AGES_OK);
    lib.add(kPatternSkeleton, skeleton);
    Blob none;
    const ages_writer none_writer = none.writer();
    CHECK(create(lib.ctx, kPatternSkeleton, &result, &none_writer) == AGES_ERR_UNSUPPORTED);
    CHECK(result.template_index == -1 && result.chain_count == 0 && !result.template_name[0]);
}

void test_chain_auto_map(const ages_space& space)
{
    Lib lib(space);
    const Space s = lib.space();
    const Humanoid a(s), b(s, 1.3f);
    add_rigs(lib, a, b);
    HumanoidRig renamed(s, b);
    const char* const names[7] = {"spine", "NECK", "LeftArm_FK", "RightArm_FK", "Left_Leg", "Right_Leg", "Tail"};
    for (int i = 0; i < 7; ++i) renamed.chains[i].name = names[i];
    renamed.add_to(lib, kRenamedRig, kTargetSkeleton);

    ages_chain_pair pairs[7];
    uint32_t count = 0;
    const auto map = lib.api->chain_auto_map;
    CHECK(map(lib.ctx, kSourceRig, kRenamedRig, AGES_CHAIN_MAP_FUZZY, nullptr, 0, &count) ==
          AGES_ERR_BUFFER_TOO_SMALL);
    CHECK(count == 7);
    CHECK(map(lib.ctx, kSourceRig, kRenamedRig, AGES_CHAIN_MAP_FUZZY, pairs, 7, &count) == AGES_OK);
    for (int i = 0; i < 6; ++i) CHECK(pairs[i].target_chain == i && pairs[i].source_chain == i);
    // Exact matching ignores case and nothing else.
    CHECK(map(lib.ctx, kSourceRig, kRenamedRig, AGES_CHAIN_MAP_EXACT, pairs, 7, &count) == AGES_OK);
    for (int i = 0; i < 7; ++i) CHECK(pairs[i].source_chain == (i < 2 ? i : -1));
    CHECK(map(lib.ctx, kSourceRig, kRenamedRig, 7, pairs, 7, &count) == AGES_ERR_INVALID_ARG);
    CHECK(map(lib.ctx, kSourceRig, 999, AGES_CHAIN_MAP_EXACT, pairs, 7, &count) == AGES_ERR_NOT_FOUND);
}

// Model transforms of a skeleton with rotation offsets and a pelvis offset applied.
void pose_with(const Humanoid& h, const ages_quat* offsets, ages_vec3 root_offset, Transform* out)
{
    const int32_t pelvis = h.find("pelvis");
    for (uint32_t b = 0; b < kBones; ++b) {
        Transform local = h.local[b];
        if (int32_t(b) == pelvis) local.t = local.t + root_offset;  // the root's rotation is identity
        local.q = ages::anim::quat_normalize(local.q * offsets[b]);
        out[b] = h.parents[b] < 0 ? local : local * out[h.parents[b]];
    }
}

void test_pose_auto_align(const ages_space& space)
{
    Lib lib(space);
    const Space s = lib.space();
    // The source is bound in an A pose, the taller target in a T pose.
    const Humanoid a(s, 1.0f, Space::deg(45.0f)), b(s, 1.3f);
    add_rigs(lib, a, b);
    Blob blob;
    Stack(a, b).cook(lib, blob);
    lib.add(kRetargeter, blob);

    ages_quat offsets[kBones];
    ages_vec3 root = {};
    const auto align = lib.api->pose_auto_align;
    for (const int32_t method : {AGES_ALIGN_CHAIN_TO_CHAIN, AGES_ALIGN_LOCAL_AXES, AGES_ALIGN_GLOBAL_AXES}) {
        CHECK(align(lib.ctx, kRetargeter, AGES_RT_TARGET, method, AGES_ALIGN_SNAP_TO_GROUND, offsets, kBones,
                    &root) == AGES_OK);
        Transform posed[kBones];
        pose_with(b, offsets, root, posed);
        float worst = 0.0f;
        for (const char* side : {"_l", "_r"}) {
            char upper[16], lower[16];
            snprintf(upper, sizeof upper, "upperarm%s", side);
            snprintf(lower, sizeof lower, "lowerarm%s", side);
            const ages_vec3 wanted = a.model[a.find(lower)].t - a.model[a.find(upper)].t;
            const ages_vec3 got = posed[b.find(lower)].t - posed[b.find(upper)].t;
            worst = fmaxf(worst, angle_between_deg(wanted, got));
        }
        const float foot = (s.vertical(posed[b.find("foot_l")].t) - s.vertical(b.model[b.find("foot_l")].t)) /
                           s.cm(1.0f);
        printf("  auto align method %d: arm direction error %.3f deg, foot height change %.4f cm\n", method, worst,
               foot);
        CHECK(worst < 1.0f);
        CHECK(fabsf(foot) < 0.1f);
    }
    CHECK(align(lib.ctx, kRetargeter, AGES_RT_TARGET, AGES_ALIGN_MESH_TO_MESH, 0, offsets, kBones, &root) ==
          AGES_ERR_UNSUPPORTED);
    CHECK(align(lib.ctx, kRetargeter, AGES_RT_TARGET, AGES_ALIGN_CHAIN_TO_CHAIN, 0, offsets, 3, &root) ==
          AGES_ERR_BUFFER_TOO_SMALL);
    CHECK(align(lib.ctx, kRetargeter, 2, AGES_ALIGN_CHAIN_TO_CHAIN, 0, offsets, kBones, &root) ==
          AGES_ERR_INVALID_ARG);
}

/* ---- baking ------------------------------------------------------------------ */
constexpr uint32_t kFrames = 40;

// A fan-out that runs the indices backwards, so jobs must not depend on order.
void AGES_CALL backwards(void*, uint32_t count, uint32_t, ages_range_fn fn, void* user)
{
    for (uint32_t i = count; i > 0; --i) fn(user, i - 1, i, 0);
}

void test_bake(const ages_space& space, bool stateful)
{
    Lib lib(space);
    lib.host.api.parallel_for = backwards;
    const Space s = lib.space();
    const Humanoid a(s), b(s, 1.3f);
    add_rigs(lib, a, b);
    Stack stack(a, b);
    stack.ops[2].lod_threshold = 0;
    ages_rt_speed_plant_chain plant_chain = {"LeftLeg", 1.0f, kSpeedCurve};
    ages_rt_speed_planting_settings plant = {};
    plant.size = sizeof plant;
    plant.version = 1;
    plant.chains = &plant_chain;
    plant.chain_count = 1;
    plant.alpha = 1.0f;
    plant.speed_threshold = s.cm(15.0f);
    plant.spring_strength = 3.0f;
    const int32_t filtered[1] = {b.find("head")};
    ages_rt_filter_bone_settings filter = {sizeof filter, 1, filtered, 1, 1.0f, 0.5f, 1.5f, 20.0f, 1};
    if (stateful) {
        stack.add(AGES_RETARGET_OP_FILTER_BONE, -1, &filter);
        stack.add(AGES_RETARGET_OP_SPEED_PLANTING, kRunIkIndex, &plant);  // reads a source curve
    }
    Blob cooked;
    stack.cook(lib, cooked);
    lib.add(kRetargeter, cooked);

    // The source clip: a walk that starts at the origin and moves forward.
    static ages_transform model[kFrames * kBones], local[kFrames * kBones];
    for (uint32_t f = 0; f < kFrames; ++f) {
        ages_transform* pose = model + f * kBones;
        walk_pose(s, a, float(f) * 0.3f, pose);
        const ages_vec3 shift = s.forward() * (s.cm(2.0f) * float(f) - s.cm(40.0f));
        for (uint32_t i = 0; i < kBones; ++i) pose[i].pos = pose[i].pos + shift;
        for (uint32_t i = 0; i < kBones; ++i) {
            const int32_t p = a.parents[i];
            local[f * kBones + i] =
                p < 0 ? pose[i] : Transform::from(pose[i]).relative_to(Transform::from(pose[p])).to_ages();
        }
    }
    Blob skeleton_a, skeleton_b;
    ages::anim::SkeletonView view_a, view_b;
    {
        const struct {
            const Humanoid& h;
            Blob& blob;
            ages::anim::SkeletonView& view;
        } sides[2] = {{a, skeleton_a, view_a}, {b, skeleton_b, view_b}};
        for (const auto& side : sides) {
            ages_skeleton_desc d = {};
            d.size = sizeof d;
            d.version = AGES_SKELETON_DESC_VERSION;
            d.bone_count = kBones;
            d.parents = side.h.parents;
            d.names = const_cast<const char**>(side.h.name_ptrs);
            d.ref_local = side.h.ref_local;
            const ages_writer writer = side.blob.writer();
            CHECK(ages::anim::skeleton_encode(lib.core_host(), d, &writer) == AGES_OK);
            CHECK(ages::anim::skeleton_open(side.blob.data, side.blob.size, &side.view) == AGES_OK);
        }
    }
    ages_clip_desc clip = {};
    clip.size = sizeof clip;
    clip.version = AGES_CLIP_DESC_VERSION;
    clip.frame_count = kFrames;
    clip.track_count = kBones;
    clip.sample_rate = 30.0f;
    clip.frames = local;
    // The foot's speed curve, low while planted, and one the retargeter only copies.
    const uint32_t curve_ids[2] = {kSpeedCurve, 99};
    float curve_values[kFrames * 2];
    for (uint32_t f = 0; f < kFrames; ++f) {
        curve_values[f * 2] = f % 10 < 6 ? 0.0f : s.cm(60.0f);
        curve_values[f * 2 + 1] = 0.1f * float(f);
    }
    clip.curve_count = 2;
    clip.curve_name_ids = curve_ids;
    clip.curve_values = curve_values;
    clip.root_motion_bone = 0;
    clip.root_motion_mode = AGES_ROOT_MOTION_EXTRACT;
    clip.compression = AGES_CLIP_COMPRESS_RAW;
    Blob source_clip;
    {
        const ages_writer writer = source_clip.writer();
        CHECK(ages::anim::clip_encode(lib.core_host(), view_a, clip, &writer) == AGES_OK);
    }
    lib.add(kSourceClip, source_clip);

    ages_retarget_bake_desc bake = {};
    bake.size = sizeof bake;
    bake.version = AGES_RETARGET_BAKE_DESC_VERSION;
    bake.retargeter = kRetargeter;
    bake.source_clip = kSourceClip;
    bake.target_skeleton = kTargetSkeleton;
    bake.compression = AGES_CLIP_COMPRESS_RAW;
    bake.root_motion_bone = AGES_ANIM_NO_BONE;
    Blob baked;
    {
        const ages_writer writer = baked.writer();
        CHECK(lib.api->bake_clip(lib.ctx, &bake, &writer) == AGES_OK);
    }
    ages::anim::ClipView view;
    CHECK(ages::anim::clip_open(baked.data, baked.size, &view) == AGES_OK);
    CHECK(view.frame_count == kFrames && view.track_count == kBones && view.sample_rate == 30.0f);
    CHECK(view.skeleton_hash == view_b.content_hash);

    // The same frames through a live instance.
    ages_retarget_instance_desc d = {sizeof d, AGES_RETARGET_INSTANCE_DESC_VERSION, kRetargeter, 0, 0, 0};
    ages_retarget_instance instance = {};
    CHECK(lib.api->retarget_create(lib.ctx, &d, &instance) == AGES_OK);
    float worst = 0.0f;
    for (uint32_t f = 0; f < kFrames; ++f) {
        ages_transform live[kBones], sampled[kBones];
        const uint32_t offset = 0;
        ages_retarget_frame frame = {};
        frame.size = sizeof frame;
        frame.version = AGES_RETARGET_FRAME_VERSION;
        frame.dt = 1.0f / 30.0f;
        frame.flags = f == 0 ? AGES_RETARGET_FRAME_RESET : 0;
        frame.instances = &instance;
        frame.instance_count = 1;
        frame.source_poses = model + f * kBones;
        frame.source_offsets = &offset;
        frame.target_poses = live;
        frame.target_offsets = &offset;
        const ages_curve_value source_curves[2] = {{curve_ids[0], curve_values[f * 2]},
                                                   {curve_ids[1], curve_values[f * 2 + 1]}};
        ages_curve_value live_curves[8];
        const uint32_t two = 2;
        uint32_t live_count = 0;
        frame.source_curves = source_curves;
        frame.source_curve_offsets = &offset;
        frame.source_curve_counts = &two;
        frame.target_curves = live_curves;
        frame.target_curve_offsets = &offset;
        frame.target_curve_counts = &live_count;
        frame.max_target_curves = 8;
        lib.api->retarget_run_range(lib.ctx, &frame, 0, 1, 0);

        // Speed, copied and remapped speed, as the live retargeter names them.
        float baked_curves[8];
        CHECK(live_count == 3 && view.curve_count == 3);
        view.sample(float(f) / 30.0f, false, sampled, baked_curves);
        for (uint32_t c = 0; c < live_count; ++c) {
            CHECK(view.curve_name_ids[c] == live_curves[c].name_id);
            CHECK(fabsf(baked_curves[c] - live_curves[c].value) < 1.0e-5f);
        }
        for (uint32_t i = 0; i < kBones; ++i) {
            const int32_t p = b.parents[i];
            if (p >= 0) sampled[i] = (Transform::from(sampled[i]) * Transform::from(sampled[p])).to_ages();
            worst = fmaxf(worst, distance(sampled[i].pos, live[i].pos));
        }
    }
    const float worst_cm = worst / s.cm(1.0f);
    printf("  bake (%s): worst difference from a live retarget %.4f cm\n", stateful ? "in order" : "fanned out",
           worst_cm);
    CHECK(worst_cm < 0.1f);

    // Without a curve remap op the source clip's curves are kept as they are.
    constexpr ages_asset_id kPlainRetargeter = 30;
    stack.ops[5].enabled = 0;
    Blob plain;
    stack.cook(lib, plain);
    lib.add(kPlainRetargeter, plain);
    bake.retargeter = kPlainRetargeter;
    Blob copied;
    {
        const ages_writer writer = copied.writer();
        CHECK(lib.api->bake_clip(lib.ctx, &bake, &writer) == AGES_OK);
    }
    ages::anim::ClipView kept;
    CHECK(ages::anim::clip_open(copied.data, copied.size, &kept) == AGES_OK);
    CHECK(kept.curve_count == 2 && kept.curve_name_ids[0] == kSpeedCurve && kept.curve_name_ids[1] == 99);
    for (uint32_t f = 0; f < kFrames; ++f) {
        float values[2];
        kept.sample(float(f) / 30.0f, false, nullptr, values);
        CHECK(fabsf(values[0] - curve_values[f * 2]) < 1.0e-5f * s.cm(100.0f));
        CHECK(fabsf(values[1] - curve_values[f * 2 + 1]) < 1.0e-5f);
    }
    bake.retargeter = kRetargeter;

    bake.source_clip = 999;
    const ages_writer writer = baked.writer();
    CHECK(lib.api->bake_clip(lib.ctx, &bake, &writer) == AGES_ERR_NOT_FOUND);
    bake.source_clip = kSourceClip;
    bake.target_skeleton = kSourceSkeleton;
    CHECK(lib.api->bake_clip(lib.ctx, &bake, &writer) == AGES_ERR_INVALID_ARG);
}

// settings_default covers every solver and op kind; null settings cook exactly
// like the defaults written out.
void test_settings(const ages_space& space)
{
    Lib lib(space);
    alignas(16) unsigned char buffer[256];
    const uint32_t full = sizeof buffer;
    for (int32_t kind = 1; kind <= AGES_IK_SOLVER_STRETCH_LIMB; ++kind) {
        memset(buffer, 0, sizeof buffer);
        memcpy(buffer, &full, sizeof full);
        CHECK(lib.api->settings_default(lib.ctx, AGES_RETARGET_SETTINGS_SOLVER | kind, buffer) == AGES_OK);
        uint32_t head[2];
        memcpy(head, buffer, sizeof head);
        CHECK(head[0] == full && head[1] == 1);
    }
    for (int32_t kind = 1; kind <= AGES_RETARGET_OP_RETARGET_POSE; ++kind) {
        memset(buffer, 0, sizeof buffer);
        memcpy(buffer, &full, sizeof full);
        CHECK(lib.api->settings_default(lib.ctx, AGES_RETARGET_SETTINGS_OP | kind, buffer) == AGES_OK);
    }
    memcpy(buffer, &full, sizeof full);
    CHECK(lib.api->settings_default(lib.ctx, AGES_RETARGET_SETTINGS_SOLVER | 7, buffer) == AGES_ERR_INVALID_ARG);
    CHECK(lib.api->settings_default(lib.ctx, AGES_RETARGET_SETTINGS_OP | 21, buffer) == AGES_ERR_INVALID_ARG);
    CHECK(lib.api->settings_default(lib.ctx, AGES_RETARGET_OP_FK_CHAINS, buffer) == AGES_ERR_INVALID_ARG);

    ages_fbik_settings fbik = {};
    fbik.size = sizeof fbik;
    CHECK(lib.api->settings_default(lib.ctx, AGES_RETARGET_SETTINGS_SOLVER | AGES_IK_SOLVER_FULL_BODY, &fbik) == AGES_OK);
    CHECK(fbik.iterations == 20 && fbik.over_relaxation == 1.3f && fbik.root_behavior == AGES_FBIK_ROOT_PREPULL);
    ages_rt_speed_planting_settings plant = {};
    plant.size = sizeof plant;
    CHECK(lib.api->settings_default(lib.ctx, AGES_RETARGET_SETTINGS_OP | AGES_RETARGET_OP_SPEED_PLANTING, &plant) ==
          AGES_OK);
    CHECK(plant.stiffness == 250.0f && fabsf(plant.speed_threshold - lib.space().cm(15.0f)) < 1.0e-6f);

    // The FK, Run IK and IK chain ops of the stack carry their defaults; null
    // pointers instead must cook to the same blob.
    const Space sp = lib.space();
    const Humanoid a(sp), b(sp, 1.2f);
    add_rigs(lib, a, b);
    Stack explicit_stack(a, b), null_stack(a, b);
    null_stack.ops[1].settings = nullptr;
    null_stack.ops[2].settings = nullptr;
    null_stack.ops[3].settings = nullptr;
    Blob one, two;
    explicit_stack.cook(lib, one);
    null_stack.cook(lib, two);
    CHECK(one.size == two.size && memcmp(one.data, two.data, one.size) == 0);
}

}  // namespace

int main()
{
    const ages_space spaces[] = {space_z_up_lh_cm(), space_y_up_lh_m(), space_y_up_rh_m()};
    for (const ages_space& space : spaces) {
        test_settings(space);
        test_rig_templates(space);
        test_rig_auto_create(space);
        test_chain_auto_map(space);
        test_pose_auto_align(space);
        test_bake(space, false);
        test_bake(space, true);
    }
    printf("AGES-PASS retarget_tools\n");
    return 0;
}
