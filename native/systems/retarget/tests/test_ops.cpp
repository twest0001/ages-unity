// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The goal, chain and pose ops, each against the same stack without it.
#include "tests/retarget_scene.hpp"

using namespace rt_test;

namespace {


// One retarget instance over its own library, with the base stack plus whatever
// the test adds before start().
float quat_angle(ages_quat a, ages_quat b) { return ages::anim::quat_angle_between(a, b); }

/* ---- goal ops ---------------------------------------------------------------- */
void test_offset_and_scale(const ages_space& space)
{
    Scene base(space);
    base.start();
    base.frame();

    Scene offset(space);
    ages_rt_offset_chain chain = {};
    chain.target_chain = "LeftArm";
    chain.alpha = 1.0f;
    chain.global_translation = offset.s.up() * offset.s.cm(5.0f);
    chain.global_rotation = chain.local_rotation = ages::dmath::quat_identity();
    ages_rt_offset_goals_settings offsets = {sizeof offsets, 1, &chain, 1, 1.0f, 1.0f, 1.0f};
    offset.stack.add(AGES_RETARGET_OP_OFFSET_GOALS, kRunIkIndex, &offsets);
    offset.start();
    offset.frame();
    const float miss = offset.cm(offset.at("hand_l"), base.at("hand_l") + offset.s.up() * offset.s.cm(5.0f));
    printf("  offset goal: hand %.3f cm from the offset position\n", miss);
    CHECK(miss < 1.0f);

    Scene scaled(space);
    ages_rt_scale_chain shorter = {"LeftArm", 1.0f, 1.0f, 0.8f, 0};
    ages_rt_scale_goals_settings scales = {sizeof scales, 1, &shorter, 1, 1.0f};
    scaled.stack.add(AGES_RETARGET_OP_SCALE_GOALS, kRunIkIndex, &scales);
    scaled.start();
    scaled.frame();
    // The goal moves a fifth of the way to the shoulder (which the solve may then
    // move a little).
    const ages_vec3 shoulder = base.at("upperarm_l");
    const ages_vec3 wanted = shoulder + (base.at("hand_l") - shoulder) * 0.8f;
    const float short_miss = scaled.cm(scaled.at("hand_l"), wanted);
    printf("  scale goal along the chain: hand %.3f cm from the scaled position\n", short_miss);
    CHECK(short_miss < 1.0f);

    // A runtime alpha of zero takes the op out.
    CHECK(scaled.lib.api->retarget_set_param(scaled.lib.ctx, scaled.run.handles[0], 6,
                                             AGES_RETARGET_PARAM_OP_ALPHA, 0.0f) == AGES_OK);
    scaled.frame();
    CHECK(scaled.cm(scaled.at("hand_l"), base.at("hand_l")) < 0.05f);
}

void test_blend_to_source(const ages_space& space)
{
    Scene base(space, 1.3f);
    base.start();
    base.frame();

    Scene blend(space, 1.3f);
    ages_rt_blend_chain chain = {};
    chain.target_chain = "LeftArm";
    chain.blend_to_source = 1.0f;
    chain.translation_alpha = 1.0f;
    for (float& w : chain.translation_axis_alpha) w = 1.0f;
    ages_rt_blend_to_source_settings settings = {sizeof settings, 1, &chain, 1, 1.0f};
    blend.stack.add(AGES_RETARGET_OP_BLEND_TO_SOURCE, kRunIkIndex, &settings);
    blend.start();
    blend.frame();
    const ages_vec3 wanted = blend.run.source[blend.a.find("hand_l")].pos;
    const float before = base.cm(base.at("hand_l"), wanted), after = blend.cm(blend.at("hand_l"), wanted);
    printf("  blend to source: hand %.2f cm from the source hand (%.2f without)\n", after, before);
    CHECK(after < before * 0.3f);
}

void test_stride_warping(const ages_space& space)
{
    Scene base(space);
    base.start();
    base.frame();

    Scene warped(space);
    ages_rt_stride_warping_settings settings = {};
    settings.size = sizeof settings;
    settings.version = 1;
    settings.alpha = 1.0f;
    settings.warp_forwards = 1.0f;
    settings.warp_splay = 1.5f;
    warped.stack.add(AGES_RETARGET_OP_STRIDE_WARPING, kRunIkIndex, &settings);
    warped.start();
    warped.frame();
    const auto width = [](const Scene& scene) {
        return scene.s.component(scene.at("foot_r") - scene.at("foot_l"), AGES_AXIS_RIGHT) / scene.s.cm(1.0f);
    };
    // Goals not in the warp (the hands) are still goals of the warp: all four
    // define the body, so only the feet are checked.
    printf("  stride splay 1.5: stance %.2f cm from %.2f\n", width(warped), width(base));
    CHECK(width(warped) > width(base) * 1.3f && width(warped) < width(base) * 1.7f);
}

void test_floor_constraint(const ages_space& space)
{
    ages_rt_floor_toe toe = {};
    ages_rt_floor_chain chain = {};
    chain.target_chain = "RightLeg";
    chain.enabled = 1;
    chain.alpha = 1.0f;
    chain.use_foot = 1;
    ages_rt_floor_constraint_settings settings = {sizeof settings, 1, &chain, 1, 1.0f, 0, 0};

    const auto configure = [&](Scene& scene, bool toes) {
        const Space& s = scene.s;
        chain.foot_medial_offset = chain.foot_lateral_offset = s.cm(10.0f);
        chain.foot_heel_offset = chain.foot_toe_offset = s.cm(10.0f);
        chain.toes_alpha = 1.0f;
        chain.toes_responsiveness = 0.02f;
        chain.toes_cutoff_frequency = 8.0f;
        chain.toes_velocity_cutoff_frequency = 1.0f;
        toe = {scene.b.find("ball_r"), s.cm(4.0f), 0.0f, 0.0f};
        chain.use_toes = toes ? 1 : 0;
        chain.toe_count = toes ? 1 : 0;
        chain.toes = toes ? &toe : nullptr;
        settings.height_falloff_offset = s.cm(8.0f);
        settings.height_falloff_distance = s.cm(20.0f);
        scene.stack.add(AGES_RETARGET_OP_FLOOR_CONSTRAINT, kRunIkIndex, &settings);
    };

    // The source sinks 15 cm into the floor.
    Scene base(space);
    base.start();
    base.shift(base.s.up() * base.s.cm(-15.0f));
    base.frame();
    Scene floored(space);
    configure(floored, false);
    floored.start();
    floored.shift(floored.s.up() * floored.s.cm(-15.0f));
    floored.frame();
    printf("  floor constraint: foot at %.2f cm (%.2f without)\n", floored.height_cm("foot_r"),
           base.height_cm("foot_r"));
    CHECK(base.height_cm("foot_r") < 0.0f);
    CHECK(fabsf(floored.height_cm("foot_r") - 9.0f) < 1.0f);

    // The foot pitched toes-down: the toe bends so its tip stays on the floor.
    const auto tip_height = [](Scene& scene) {
        const int32_t ball = scene.b.find("ball_r");
        ages_vec3 tip = scene.b.model[ball].t + scene.s.forward() * scene.s.cm(4.0f);
        tip = scene.s.horizontal(tip);
        const Transform posed = Transform::from(scene.run.target[ball]);
        return scene.s.vertical(posed.transform_position(scene.b.model[ball].inverse_transform_position(tip))) /
               scene.s.cm(1.0f);
    };
    const auto pitch_foot = [](Scene& scene) {
        const int32_t foot = scene.a.find("foot_r"), ball = scene.a.find("ball_r");
        const ages_quat pitch = ages::anim::quat_from_to(
            scene.s.forward(), scene.s.forward() * cosf(0.8f) - scene.s.up() * sinf(0.8f));
        scene.run.source[foot].rot = pitch * scene.run.source[foot].rot;
        scene.run.source[ball].rot = pitch * scene.run.source[ball].rot;
        scene.run.source[ball].pos = scene.run.source[foot].pos +
                                      pitch * (scene.a.model[ball].t - scene.a.model[foot].t);
    };
    Scene stiff(space);
    configure(stiff, false);
    stiff.start();
    pitch_foot(stiff);
    stiff.frame();
    Scene bent(space);
    configure(bent, true);
    bent.start();
    pitch_foot(bent);
    bent.frame();
    printf("  toe constraint: tip at %.2f cm (%.2f without)\n", tip_height(bent), tip_height(stiff));
    CHECK(tip_height(stiff) < -0.5f);
    CHECK(tip_height(bent) > -0.2f);
}

void test_speed_planting(const ages_space& space, int32_t method)
{
    Scene scene(space);
    ages_rt_speed_plant_chain chain = {"LeftLeg", 1.0f, kSpeedCurve};
    ages_rt_speed_planting_settings settings = {};
    settings.size = sizeof settings;
    settings.version = 1;
    settings.chains = &chain;
    settings.chain_count = 1;
    settings.alpha = 1.0f;
    settings.speed_threshold = scene.s.cm(15.0f);
    settings.blend_method = method;
    settings.max_blend_speed = scene.s.cm(900.0f);
    settings.time_to_max_speed = 0.2f;
    settings.arrival_speed_gain = 10.0f;
    settings.spring_strength = 3.0f;
    scene.stack.add(AGES_RETARGET_OP_SPEED_PLANTING, kRunIkIndex, &settings);
    scene.start();

    scene.run.source_curves[0].value = 0.0f;
    scene.frame();
    const ages_vec3 planted = scene.at("foot_l");
    // The body moves on 5 cm while the foot is slower than the threshold.
    scene.shift(scene.s.forward() * scene.s.cm(5.0f));
    scene.frame();
    const float slid = scene.cm(scene.at("foot_l"), planted);
    // Released, the foot catches up.
    scene.run.source_curves[0].value = scene.s.cm(100.0f);
    for (int i = 0; i < 90; ++i) scene.frame();
    const float moved =
        scene.s.component(scene.at("foot_l") - planted, AGES_AXIS_FORWARD) / scene.s.cm(1.0f);
    printf("  speed planting (method %d): slid %.3f cm while planted, %.2f cm after release\n", method, slid, moved);
    CHECK(slid < 0.5f);
    CHECK(fabsf(moved - 5.0f) < 1.0f);
}

/* ---- chain and pose ops ------------------------------------------------------ */
void test_stretch_and_pole(const ages_space& space)
{
    Scene base(space);
    base.start();
    base.frame();

    Scene longer(space);
    ages_rt_stretch_chain chain = {"LeftArm", 1, 0.0f, 1.2f, 0};
    ages_rt_stretch_chain_settings stretch = {sizeof stretch, 1, &chain, 1, 0};
    longer.stack.add(AGES_RETARGET_OP_STRETCH_CHAIN, -1, &stretch);
    longer.start();
    longer.frame();
    for (const auto& pair : {std::initializer_list<const char*>{"upperarm_l", "lowerarm_l"},
                             std::initializer_list<const char*>{"lowerarm_l", "hand_l"},
                             std::initializer_list<const char*>{"hand_l", "index_01_l"}}) {
        const char* const* bones = pair.begin();
        const float ratio = longer.cm(longer.at(bones[0]), longer.at(bones[1])) /
                            base.cm(base.at(bones[0]), base.at(bones[1]));
        CHECK(fabsf(ratio - (bones[1][0] == 'i' ? 1.0f : 1.2f)) < 1.0e-3f);
    }

    // Matching chains need no correction; a static offset turns the knee about the
    // hip-to-foot line and leaves the foot where it was.
    ages_rt_pole_chain pole_chain = {"LeftLeg", 1, 1.0f, 0.0f, 0};
    ages_rt_align_pole_settings pole = {sizeof pole, 1, &pole_chain, 1, 1.0f};
    Scene matched(space);
    matched.stack.add(AGES_RETARGET_OP_ALIGN_POLE, -1, &pole);
    matched.start();
    matched.frame();
    CHECK(matched.cm(matched.at("calf_l"), base.at("calf_l")) < 0.05f);

    pole_chain.static_angular_offset = 0.3f;
    Scene turned(space);
    turned.stack.add(AGES_RETARGET_OP_ALIGN_POLE, -1, &pole);
    turned.start();
    turned.frame();
    const ages_vec3 axis = ages::dmath::normalize(base.at("foot_l") - base.at("thigh_l"));
    const auto out = [&](const Scene& scene) {
        const ages_vec3 v = scene.at("calf_l") - scene.at("thigh_l");
        return ages::dmath::normalize(v - axis * ages::dmath::dot(v, axis));
    };
    const float angle = angle_between_deg(out(base), out(turned));
    printf("  align pole: knee turned %.2f deg for 17.19, foot moved %.4f cm\n", angle,
           turned.cm(turned.at("foot_l"), base.at("foot_l")));
    CHECK(fabsf(angle - 17.1887f) < 0.2f);
    CHECK(turned.cm(turned.at("foot_l"), base.at("foot_l")) < 0.01f);

    // The source thigh twisted about its hip-to-foot line: the target's follows,
    // from either side.
    for (const float yaw : {0.5f, -0.5f}) {
        Scene follow(space);
        pole_chain.static_angular_offset = 0.0f;
        follow.stack.ops[1].enabled = 0;  // no FK and no IK: only the align op moves the leg
        follow.stack.ops[kRunIkIndex].enabled = 0;
        follow.stack.add(AGES_RETARGET_OP_ALIGN_POLE, -1, &pole);
        follow.start();
        follow.a.model_pose(follow.run.source);
        const int32_t hip = follow.a.find("thigh_l"), knee = follow.a.find("calf_l"),
                      foot = follow.a.find("foot_l");
        const ages_vec3 pivot = follow.run.source[hip].pos;
        const ages_vec3 line = ages::dmath::normalize(follow.run.source[foot].pos - pivot);
        const ages_quat q = ages::dmath::quat_axis_angle(line, yaw);
        for (const int32_t bone : {hip, knee}) {
            follow.run.source[bone].rot = q * follow.run.source[bone].rot;
            follow.run.source[bone].pos = pivot + q * (follow.run.source[bone].pos - pivot);
        }
        follow.frame();
        CHECK(quat_angle(follow.rotation("thigh_l"), q * follow.b.model[hip].q) < 0.02f);
    }
}

void test_pin_and_additive(const ages_space& space)
{
    Scene pinned(space, 1.3f);
    ages_rt_bone_pair pair = {pinned.a.find("hand_r"), pinned.b.find("hand_r")};
    ages_rt_pin_bone_settings pin = {};
    pin.size = sizeof pin;
    pin.version = 1;
    pin.pairs = &pair;
    pin.pair_count = 1;
    pin.copy_from_skeleton = AGES_RT_SOURCE;
    pin.copy_translation = pin.copy_rotation = pin.copy_scale = 1;
    pin.propagate_to_children = 1;
    pin.global_offset = pin.local_offset = Transform().to_ages();
    pinned.stack.add(AGES_RETARGET_OP_PIN_BONE, -1, &pin);
    pinned.start();
    pinned.frame();
    const ages_vec3 source_hand = pinned.run.source[pair.copy_from].pos;
    CHECK(pinned.cm(pinned.at("hand_r"), source_hand) < 0.01f);
    const float finger = pinned.cm(pinned.b.model[pinned.b.find("hand_r")].t, pinned.b.model[pinned.b.find("index_01_r")].t);
    CHECK(fabsf(pinned.cm(pinned.at("hand_r"), pinned.at("index_01_r")) - finger) < 0.01f);  // carried along

    Scene base(space);
    base.start();
    base.frame();
    Scene added(space);
    ages_quat offsets[kBones];
    for (ages_quat& q : offsets) q = ages::dmath::quat_identity();
    offsets[added.b.find("head")] = ages::dmath::quat_axis_angle(added.s.up(), 0.5f);
    const ages_retarget_pose_desc pose = {"Lean", offsets, added.s.up() * added.s.cm(10.0f), kBones};
    // Pose 0 is the one in use; the additive pose is a second one.
    ages_quat neutral[kBones];
    for (ages_quat& q : neutral) q = ages::dmath::quat_identity();
    const ages_retarget_pose_desc poses[2] = {{"Neutral", neutral, {0, 0, 0}, kBones}, pose};
    added.stack.desc.target_poses = poses;
    added.stack.desc.target_pose_count = 2;
    ages_rt_additive_pose_settings additive = {sizeof additive, 1, "Lean", 1.0f, AGES_ANIM_NO_BONE};
    added.stack.add(AGES_RETARGET_OP_ADDITIVE_POSE, -1, &additive);
    added.start();
    added.frame();
    CHECK(fabsf(added.height_cm("pelvis") - base.height_cm("pelvis") - 10.0f) < 0.01f);
    CHECK(fabsf(quat_angle(added.rotation("head"), base.rotation("head")) - 0.5f) < 1.0e-3f);
}

void test_filter_bone(const ages_space& space)
{
    Scene scene(space);
    const int32_t head = scene.b.find("head");
    const int32_t bones[1] = {head};
    ages_rt_filter_bone_settings settings = {sizeof settings, 1, bones, 1, 1.0f, 0.5f, 1.5f, 20.0f, 1};
    scene.stack.add(AGES_RETARGET_OP_FILTER_BONE, -1, &settings);
    scene.start();
    scene.frame();
    const ages_quat rest = scene.rotation("head");
    const int32_t neck = scene.a.find("neck"), source_head = scene.a.find("head");
    const ages_quat turn = ages::dmath::quat_axis_angle(scene.s.up(), 1.0f);
    for (const int32_t bone : {neck, source_head})
        scene.run.source[bone].rot = turn * scene.run.source[bone].rot;
    scene.frame();
    const float lagged = quat_angle(scene.rotation("head"), rest);
    printf("  filter bone: head turned %.3f of 1 rad on the first frame\n", lagged);
    CHECK(lagged > 0.01f && lagged < 0.9f);
    scene.frame(AGES_RETARGET_FRAME_RESET);
    CHECK(fabsf(quat_angle(scene.rotation("head"), rest) - 1.0f) < 1.0e-3f);
}

void test_state(const ages_space& space)
{
    Everything all;
    Scene first(space, 1.2f);
    all.add(first.stack, first.s, first.b);
    first.start();
    for (int frame = 0; frame < 5; ++frame) everything_frame(first, frame);

    Blob state;
    ages_writer writer = state.writer();
    CHECK(first.lib.desc->state_save(first.lib.ctx, &writer) == AGES_OK);

    Everything copy;
    Scene second(space, 1.2f);
    copy.add(second.stack, second.s, second.b);
    second.start();
    CHECK(second.lib.desc->state_load(second.lib.ctx, state.data, state.size) == AGES_OK);
    second.run.handles[0] = first.run.handles[0];
    for (int frame = 5; frame < 9; ++frame) {
        everything_frame(first, frame);
        everything_frame(second, frame);
        CHECK(memcmp(first.run.target, second.run.target, sizeof(ages_transform) * kBones) == 0);
        for (uint32_t i = 0; i < kBones; ++i) {
            const ages_vec3 p = first.run.target[i].pos;
            CHECK(ages::anim::finitef(ages::dmath::length(p)));
        }
    }
}

void test_corrupt(const ages_space& space)
{
    Everything all;
    Lib lib(space);
    const Space s = lib.space();
    const Humanoid a(s), b(s, 1.2f);
    add_rigs(lib, a, b);
    Stack stack(a, b);
    stack.ops[kRunIkIndex].lod_threshold = 0;
    all.add(stack, s, b);
    Blob blob;
    stack.cook(lib, blob);

    uint8_t* copy = static_cast<uint8_t*>(malloc(blob.size));
    uint32_t seed = 987654, accepted = 0;
    for (int round = 0; round < 3000; ++round) {
        memcpy(copy, blob.data, blob.size);
        for (int e = 0; e <= round % 3; ++e) {
            seed = seed * 1664525u + 1013904223u;
            const uint64_t at = sizeof(ages_asset_header) + seed % (blob.size - sizeof(ages_asset_header));
            seed = seed * 1664525u + 1013904223u;
            copy[at] = uint8_t(seed >> 13);
        }
        ages_asset_header header;
        memcpy(&header, copy, sizeof header);
        header.content_hash = ages::anim::fnv1a64(copy + sizeof header, blob.size - sizeof header);
        memcpy(copy, &header, sizeof header);
        if (lib.api->asset_register(lib.ctx, kRetargeter, copy, blob.size, AGES_ASSET_REG_COPY) != AGES_OK) continue;
        ++accepted;
        {
            Run run(lib, 1);
            walk_pose(s, a, float(round), run.source);
            run.run();
            run.run();
            CHECK(lib.api->retarget_destroy(lib.ctx, run.handles[0]) == AGES_OK);
        }
        CHECK(lib.api->asset_unregister(lib.ctx, kRetargeter) == AGES_OK);
    }
    free(copy);
    printf("  corrupt op stacks: %u of 3000 mutations were still valid\n", accepted);
}

}  // namespace

int main()
{
    const ages_space spaces[] = {space_z_up_lh_cm(), space_y_up_lh_m(), space_y_up_rh_m()};
    for (const ages_space& space : spaces) {
        test_offset_and_scale(space);
        test_blend_to_source(space);
        test_stride_warping(space);
        test_floor_constraint(space);
        test_speed_planting(space, AGES_RT_PLANT_SPRING);
        test_speed_planting(space, AGES_RT_PLANT_MOVE_TOWARDS);
        test_stretch_and_pole(space);
        test_pin_and_additive(space);
        test_filter_bone(space);
        test_state(space);
    }
    test_corrupt(spaces[0]);
    printf("AGES-PASS retarget_goal_pose_ops\n");
    return 0;
}
