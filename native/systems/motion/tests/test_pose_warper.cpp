// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Orientation and stride warping through the C ABI, in all three host spaces.
#include <math.h>
#include <stdio.h>

#include "tests/mm_content.hpp"

using namespace motiontest;

namespace {

constexpr float kDt = 1.0f / 30.0f;
constexpr float kDegree = kTau / 360.0f;
constexpr uint32_t kCount = 13;
enum Bone : int32_t {
    Root, Pelvis, ThighL, CalfL, FootL, ThighR, CalfR, FootR, Spine1, Spine2, IkRoot, IkFootL, IkFootR
};
const int32_t kRigParents[kCount] = {-1, Root, Pelvis, ThighL, CalfL, Pelvis, ThighR, CalfR,
                                     Pelvis, Spine1, Root, IkRoot, IkRoot};
constexpr float kSwing = 20 * kDegree;
constexpr float kLeg = 0.9f;

// A split stance in data space (right, up, forward metres), IK feet on the FK feet.
void stance(ages_transform* out)
{
    for (uint32_t i = 0; i < kCount; ++i) {
        out[i] = ages_transform{};
        out[i].rot = dmath::quat_identity();
        out[i].scale = ages_vec3{1, 1, 1};
    }
    out[Pelvis].pos = {0, 1.0f, 0};
    out[ThighL].pos = {-0.1f, 0, 0};
    out[ThighR].pos = {0.1f, 0, 0};
    out[CalfL].pos = out[CalfR].pos = out[FootL].pos = out[FootR].pos = {0, -0.45f, 0};
    out[ThighL].rot = axis_angle(1, 0, 0, -kSwing);  // left leg forward
    out[ThighR].rot = axis_angle(1, 0, 0, kSwing);
    out[Spine1].pos = out[Spine2].pos = {0, 0.25f, 0};
    float s, c;
    dmath::sincos(kSwing, &s, &c);
    out[IkFootL].pos = {-0.1f, 1.0f - kLeg * c, kLeg * s};
    out[IkFootR].pos = {0.1f, 1.0f - kLeg * c, -kLeg * s};
}

// Model-space bone in data units.
struct Model {
    ages_vec3 at[kCount];  // (right, up, forward) metres
    float yaw[kCount];     // radians, turning right
};

struct Rig {
    Library lib;
    Basis basis;
    ages_pose_warper warper = {};
    ages_transform pose[kCount];
    ages_transform root_motion = {};

    explicit Rig(const SpaceDef& space = kSpaces[1]) : lib(space), basis{space}
    {
        ages_transform ref[kCount], data[kCount];
        stance(data);
        for (uint32_t i = 0; i < kCount; ++i) ref[i] = basis.transform(data[i]);
        const char* names[kCount] = {"root",    "pelvis", "thigh_l", "calf_l", "foot_l",  "thigh_r", "calf_r",
                                     "foot_r",  "spine1", "spine2",  "ik_root", "ik_l",   "ik_r"};
        ages_skeleton_desc d = {};
        d.size = sizeof d;
        d.version = AGES_SKELETON_DESC_VERSION;
        d.bone_count = kCount;
        d.parents = kRigParents;
        d.names = names;
        d.ref_local = ref;
        Bytes blob{ages::Host(&lib.host.api)};
        const ages_writer w = blob.writer();
        CHECK(ages::anim::skeleton_encode(ages::Host(&lib.host.api), d, &w) == AGES_OK);
        CHECK(lib.api->asset_register(lib.ctx, kSkeletonId, blob.data.data(), blob.data.size(),
                                      AGES_ASSET_REG_COPY) == AGES_OK);
        reset();
    }
    void reset()
    {
        ages_transform data[kCount];
        stance(data);
        for (uint32_t i = 0; i < kCount; ++i) pose[i] = basis.transform(data[i]);
        root_motion = ages_transform{};
        root_motion.rot = dmath::quat_identity();
        root_motion.scale = ages_vec3{1, 1, 1};
    }
    Model model() const
    {
        ages_transform m[kCount];
        Model out;
        for (uint32_t i = 0; i < kCount; ++i) {
            const int32_t p = kRigParents[i];
            m[i] = pose[i];
            if (p >= 0) {
                m[i].pos = dmath::add(m[p].pos, dmath::quat_rotate(m[p].rot, pose[i].pos));
                m[i].rot = dmath::quat_mul(m[p].rot, pose[i].rot);
            }
            const float unit = basis.def.meters_per_unit;
            out.at[i] = ages_vec3{dmath::dot(m[i].pos, basis.dir({1, 0, 0})) * unit,
                                  dmath::dot(m[i].pos, basis.dir({0, 1, 0})) * unit,
                                  dmath::dot(m[i].pos, basis.dir({0, 0, 1})) * unit};
            const ages_vec3 f = dmath::quat_rotate(m[i].rot, basis.dir({0, 0, 1}));
            out.yaw[i] = dmath::atan2(dmath::dot(f, basis.dir({1, 0, 0})), dmath::dot(f, basis.dir({0, 0, 1})));
        }
        return out;
    }
};

const int32_t kSpineBones[2] = {Spine2, Spine1};  // any order
const int32_t kIkFeet[2] = {IkFootL, IkFootR};
const ages_stride_leg kLegs[2] = {{IkFootL, FootL, ThighL, 0}, {IkFootR, FootR, ThighR, 0}};

// A warper desc with its own settings; a copy points at its own copies.
struct WarpDesc : ages_pose_warper_desc {
    ages_orientation_warp_settings o;
    ages_stride_warp_settings st;
    WarpDesc() : ages_pose_warper_desc{}, o{}, st{} { point(); }
    WarpDesc(const WarpDesc& x) : ages_pose_warper_desc(x), o(x.o), st(x.st) { point(); }
    WarpDesc& operator=(const WarpDesc& x)
    {
        ages_pose_warper_desc::operator=(x);
        o = x.o;
        st = x.st;
        point();
        return *this;
    }
    void point()
    {
        orientation_settings = &o;
        stride_settings = &st;
    }
};

WarpDesc warper_desc(uint32_t features, uint32_t stride_flags = 0)
{
    WarpDesc d;
    d.size = sizeof(ages_pose_warper_desc);
    d.version = AGES_POSE_WARPER_DESC_VERSION;
    d.skeleton = kSkeletonId;
    d.features = features;
    d.root_bone = Root;
    d.spine_bones = kSpineBones;
    d.spine_count = 2;
    d.ik_foot_bones = kIkFeet;
    d.ik_foot_count = 2;
    d.legs = kLegs;
    d.leg_count = 2;
    d.pelvis_bone = Pelvis;
    d.o.size = sizeof d.o;
    d.o.version = AGES_ORIENTATION_WARP_SETTINGS_VERSION;
    d.o.rotation_interp_speed = -1.0f;  // no smoothing
    d.st.size = sizeof d.st;
    d.st.version = AGES_STRIDE_WARP_SETTINGS_VERSION;
    d.st.flags = stride_flags;
    return d;
}

void create(Rig& rig, const ages_pose_warper_desc& d)
{
    CHECK(rig.lib.api->pose_warper_create(rig.lib.ctx, &d, &rig.warper) == AGES_OK);
}

// Inputs in data space.
struct In {
    float angle = 0.0f, scale = 1.0f, weight = 1.0f;
    ages_vec3 locomotion = {0, 0, 0}, root_velocity = {0, 0, 0};
    int32_t mode = AGES_POSE_WARP_MODE_MANUAL;
};

void step(Rig& rig, const In& in)
{
    rig.reset();
    ages_pose_warp_input input = {};
    input.locomotion_velocity = rig.basis.point(in.locomotion);
    input.root_motion_velocity = rig.basis.point(in.root_velocity);
    input.orientation_angle = in.angle;  // about up, turning right
    input.stride_scale = in.scale;
    input.weight = in.weight;
    input.mode = in.mode;
    rig.root_motion.pos = rig.basis.point(ages::dmath::scale(in.root_velocity, kDt));
    const uint32_t offset = 0;
    ages_pose_warp_frame f = {};
    f.size = sizeof f;
    f.version = AGES_POSE_WARP_FRAME_VERSION;
    f.dt = kDt;
    f.instances = &rig.warper;
    f.instance_count = 1;
    f.inputs = &input;
    f.poses = rig.pose;
    f.pose_offsets = &offset;
    f.root_motion = &rig.root_motion;
    rig.lib.api->pose_warp_range(rig.lib.ctx, &f, 0, 1, 0);
}

ages_vec3 turned(ages_vec3 v, float angle)  // data space, turning right
{
    return dmath::quat_rotate(axis_angle(0, 1, 0, angle), v);
}

bool near3(ages_vec3 a, ages_vec3 b, float tolerance = 1.0e-4f) { return dmath::distance(a, b) <= tolerance; }

bool unchanged(const Model& a, const Model& b)
{
    for (uint32_t i = 0; i < kCount; ++i)
        if (!near3(a.at[i], b.at[i], 1.0e-5f) || fabsf(a.yaw[i] - b.yaw[i]) > 1.0e-5f) return false;
    return true;
}

// The angle a positive orientation_angle turns in this host space, seen as a
// right turn: a rotation about `up` has the handedness of the space.
float right_turn(const Basis& basis)
{
    const ages_quat q = dmath::quat_axis_angle(basis.dir({0, 1, 0}), 1.0f);
    const ages_vec3 f = dmath::quat_rotate(q, basis.dir({0, 0, 1}));
    return dmath::dot(f, basis.dir({1, 0, 0})) > 0.0f ? 1.0f : -1.0f;
}

void test_orientation()
{
    for (const SpaceDef& space : kSpaces) {
        Rig rig(space);
        const Model before = rig.model();
        create(rig, warper_desc(AGES_POSE_WARP_ORIENTATION));
        const float sign = right_turn(rig.basis);
        In in;
        in.angle = 30 * kDegree;
        step(rig, in);
        Model m = rig.model();
        const float a = sign * 30 * kDegree;
        CHECK(fabsf(m.yaw[Root] - 0.5f * a) < 1.0e-4f);  // half goes to the root
        CHECK(fabsf(m.yaw[Pelvis] - 0.5f * a) < 1.0e-4f);
        CHECK(fabsf(m.yaw[Spine2]) < 1.0e-4f);  // and the spine takes it back
        CHECK(fabsf(m.yaw[Spine1] - 0.25f * a) < 1.0e-4f);
        for (int32_t foot : kIkFeet) {
            CHECK(near3(m.at[foot], turned(before.at[foot], a)));  // IK feet get the whole angle
            CHECK(fabsf(m.yaw[foot] - 0.5f * a) < 1.0e-4f);
        }
        in.weight = 0.0f;
        step(rig, in);
        CHECK(unchanged(rig.model(), before));

        // From root motion: forward motion, movement wanted 45 degrees right.
        in = In{};
        in.mode = AGES_POSE_WARP_MODE_GRAPH;
        in.root_velocity = {0, 0, 2.0f};
        in.locomotion = turned({0, 0, 2.0f}, 45 * kDegree);
        step(rig, in);
        m = rig.model();
        CHECK(fabsf(m.yaw[Root] - 22.5f * kDegree) < 1.0e-4f);
        const ages_vec3 moved = rig.root_motion.pos;
        CHECK(near3(moved, rig.basis.point(turned({0, 0, 2.0f * kDt}, 45 * kDegree)),
                    1.0e-5f / space.meters_per_unit));
        // Backwards past the threshold: the legs run the animation in reverse.
        in.locomotion = turned({0, 0, 2.0f}, 135 * kDegree);
        step(rig, in);
        CHECK(fabsf(rig.model().yaw[Root] + 22.5f * kDegree) < 1.0e-3f);
        // Too slow to have a direction.
        in.root_velocity = {0, 0, 0.05f};
        step(rig, in);
        CHECK(fabsf(rig.model().yaw[Root]) < 1.0e-4f);
    }

    // Smoothing: the first frame snaps, later ones approach.
    Rig rig;
    WarpDesc d = warper_desc(AGES_POSE_WARP_ORIENTATION);
    d.o.rotation_interp_speed = 10.0f;
    create(rig, d);
    In in;
    in.angle = 30 * kDegree;
    step(rig, in);
    const float full = rig.model().yaw[Root];
    in.angle = 0.0f;
    step(rig, in);
    CHECK(fabsf(rig.model().yaw[Root] - full * (1.0f - 10.0f * kDt)) < 1.0e-4f);
}

void test_stride()
{
    static Model per_space[3];
    int index = 0;
    for (const SpaceDef& space : kSpaces) {
        Rig rig(space);
        const Model before = rig.model();
        // No clamp, no thigh turn: the feet scale about the point under each thigh.
        create(rig, warper_desc(AGES_POSE_WARP_STRIDE, AGES_STRIDE_ORIENT_TO_FLOOR));
        In in;
        in.scale = 1.5f;
        in.locomotion = {0, 0, 1};
        step(rig, in);
        Model m = rig.model();
        for (int32_t foot : kIkFeet) {
            CHECK(fabsf(m.at[foot].z - 1.5f * before.at[foot].z) < 1.0e-4f);
            CHECK(fabsf(m.at[foot].x - before.at[foot].x) < 1.0e-4f);
            CHECK(fabsf(m.at[foot].y - before.at[foot].y) < 1.0e-4f);
        }
        CHECK(rig.lib.api->pose_warper_destroy(rig.lib.ctx, rig.warper) == AGES_OK);

        // Defaults: thighs turn to the IK feet, feet stay within leg length,
        // and the pelvis settles lower.
        create(rig, warper_desc(AGES_POSE_WARP_STRIDE));
        in = In{};
        in.mode = AGES_POSE_WARP_MODE_GRAPH;
        in.root_velocity = {0, 0, 2.0f};
        in.locomotion = {0, 0, 3.2f};
        for (int i = 0; i < 90; ++i) step(rig, in);
        m = rig.model();
        CHECK(dmath::distance(rig.root_motion.pos, rig.basis.point({0, 0, 3.2f * kDt})) <
              1.0e-5f / space.meters_per_unit);
        CHECK(m.at[Pelvis].y < before.at[Pelvis].y - 0.001f);
        CHECK(m.at[Pelvis].y > before.at[Pelvis].y - 0.1001f);
        for (const ages_stride_leg& leg : kLegs) {
            const ages_vec3 to_ik = dmath::sub(m.at[leg.ik_foot], m.at[leg.thigh]);
            const ages_vec3 to_fk = dmath::sub(m.at[leg.foot], m.at[leg.thigh]);
            CHECK(dmath::length(to_ik) <= kLeg + 1.0e-4f);
            CHECK(dmath::dot(dmath::normalize(to_ik), dmath::normalize(to_fk)) > 0.99999f);
        }
        CHECK(m.at[IkFootL].z > before.at[IkFootL].z + 0.05f);
        CHECK(m.at[IkFootR].z < before.at[IkFootR].z - 0.05f);
        per_space[index++] = m;

        // Without root motion nothing moves; with no weight neither.
        in.root_velocity = {0, 0, 0};
        step(rig, in);
        CHECK(unchanged(rig.model(), before));
        in.root_velocity = {0, 0, 2.0f};
        in.weight = 0.0f;
        step(rig, in);
        CHECK(unchanged(rig.model(), before));
    }
    float worst = 0.0f;
    for (int s = 0; s < 3; s += 2)
        for (uint32_t i = 0; i < kCount; ++i) {
            const float scale = 1.0f + dmath::length(per_space[1].at[i]);
            worst = fmaxf(worst, dmath::distance(per_space[1].at[i], per_space[s].at[i]) / scale);
        }
    printf("stride warp space difference %.2e\n", double(worst));
    CHECK(worst <= 1.0e-4f);
}

void test_state_and_errors()
{
    Rig a, b;
    WarpDesc d = warper_desc(AGES_POSE_WARP_ORIENTATION | AGES_POSE_WARP_STRIDE);
    d.o.rotation_interp_speed = 5.0f;
    create(a, d);
    In in;
    in.mode = AGES_POSE_WARP_MODE_GRAPH;
    in.root_velocity = {0, 0, 2.0f};
    in.locomotion = turned({0, 0, 3.0f}, 40 * kDegree);
    for (int i = 0; i < 10; ++i) step(a, in);
    Bytes state{ages::Host(&a.lib.host.api)};
    const ages_writer w = state.writer();
    CHECK(a.lib.desc->state_save(a.lib.ctx, &w) == AGES_OK);
    CHECK(b.lib.desc->state_load(b.lib.ctx, state.data.data(), state.data.size()) == AGES_OK);
    b.warper = a.warper;
    in.locomotion = turned({0, 0, 2.0f}, -20 * kDegree);
    for (int i = 0; i < 5; ++i) {
        step(a, in);
        step(b, in);
        CHECK(memcmp(a.pose, b.pose, sizeof a.pose) == 0);
    }
    for (uint64_t size = 0; size < state.data.size(); size += 97)
        CHECK(b.lib.desc->state_load(b.lib.ctx, state.data.data(), size) < 0);

    CHECK(a.lib.api->asset_unregister(a.lib.ctx, kSkeletonId) == AGES_ERR_STATE);
    CHECK(a.lib.api->pose_warper_destroy(a.lib.ctx, a.warper) == AGES_OK);
    CHECK(a.lib.api->pose_warper_destroy(a.lib.ctx, a.warper) == AGES_ERR_INVALID_HANDLE);
    ages_pose_warper none = {};
    WarpDesc bad = d;
    bad.features = AGES_POSE_WARP_SLOPE;
    CHECK(a.lib.api->pose_warper_create(a.lib.ctx, &bad, &none) == AGES_ERR_UNSUPPORTED);
    bad = d, bad.root_bone = 99;
    CHECK(a.lib.api->pose_warper_create(a.lib.ctx, &bad, &none) == AGES_ERR_INVALID_ARG);
    bad = d, bad.leg_count = 99;
    CHECK(a.lib.api->pose_warper_create(a.lib.ctx, &bad, &none) == AGES_ERR_INVALID_ARG);
    bad = d, bad.skeleton = 12345;
    CHECK(a.lib.api->pose_warper_create(a.lib.ctx, &bad, &none) == AGES_ERR_NOT_FOUND);
    bad = d, bad.version = 99;
    CHECK(a.lib.api->pose_warper_create(a.lib.ctx, &bad, &none) == AGES_ERR_VERSION);
    CHECK(a.lib.api->asset_unregister(a.lib.ctx, kSkeletonId) == AGES_OK);
}

}  // namespace

int main()
{
    test_orientation();
    test_stride();
    test_state_and_errors();
    printf("AGES-PASS motion pose warper\n");
    return 0;
}
