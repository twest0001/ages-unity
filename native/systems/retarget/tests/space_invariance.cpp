// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same scenes in the three host spaces of DESIGN section 8 give the same
// results, measured along each space's own right, up and forward.
#include "tests/retarget_scene.hpp"

using namespace rt_test;

namespace {

constexpr ages_asset_id kAutoRig = 20;
constexpr float kTolerance = 1.0e-4f;  // of a metre, and of a unit vector

// Space-independent measurements of one run, in order.
struct Values {
    static constexpr uint32_t kCapacity = 1u << 16;
    float data[kCapacity];
    uint32_t count = 0;

    void add(float v)
    {
        CHECK(count < kCapacity);
        CHECK(isfinite(v));
        data[count++] = v;
    }
    void direction(const Space& s, ages_vec3 v)
    {
        add(ages::dmath::dot(v, s.right()));
        add(ages::dmath::dot(v, s.up()));
        add(ages::dmath::dot(v, s.forward()));
    }
    void position(const Space& s, ages_vec3 p) { direction(s, p * (1.0f / s.cm(100.0f))); }
    // A rotation, as where it takes the three axes.
    void rotation(const Space& s, ages_quat q)
    {
        direction(s, q * s.right());
        direction(s, q * s.up());
        direction(s, q * s.forward());
    }
    void pose(const Space& s, const ages_transform* pose, uint32_t bones)
    {
        for (uint32_t i = 0; i < bones; ++i) {
            position(s, pose[i].pos);
            rotation(s, pose[i].rot);
        }
    }
};

// The default stack between two humanoids, proportions and bind poses differing.
void identity_retarget(const ages_space& space, Values& out)
{
    Scene scene(space);
    scene.start();
    for (int frame = 0; frame < 4; ++frame) {
        walk_pose(scene.s, scene.a, float(frame) * 0.9f, scene.run.source);
        scene.frame();
        out.pose(scene.s, scene.run.target, kBones);
    }
}

// A-pose source to a taller target through an auto-mapped retargeter.
void mapped_retarget(const ages_space& space, Values& out)
{
    Lib lib(space);
    const Space s = lib.space();
    const Humanoid a(s, 1.0f, Space::deg(45.0f)), b(s, 1.3f, 0.0f, "npc_");
    setup_auto_mapped(lib, a, b);
    Run run(lib, 1);
    for (int frame = 0; frame < 4; ++frame) {
        walk_pose(s, a, float(frame) * 1.7f, run.source);
        run.run();
        out.pose(s, run.target, kBones);
    }
}

// Every stateful op at once.
void every_op(const ages_space& space, Values& out)
{
    Everything all;
    Scene scene(space, 1.3f);
    all.add(scene.stack, scene.s, scene.b);
    scene.start();
    for (int frame = 0; frame < 8; ++frame) {
        everything_frame(scene, frame);
        out.pose(scene.s, scene.run.target, kBones);
    }
}

void solve(Lib& lib, const Humanoid& h, ages_asset_id rig, const int32_t* goals, Values& out)
{
    const Space s = lib.space();
    const char* const bones[4] = {"hand_l", "hand_r", "foot_l", "foot_r"};
    // Reachable targets, then ones out of reach.
    const ages_vec3 moves[2][4] = {
        {s.forward() * s.cm(25.0f) - s.up() * s.cm(20.0f), s.up() * s.cm(15.0f) + s.forward() * s.cm(10.0f),
         s.up() * s.cm(30.0f) + s.forward() * s.cm(10.0f), s.right() * s.cm(8.0f)},
        {s.right() * s.cm(-90.0f), s.right() * s.cm(90.0f), s.up() * s.cm(-40.0f), s.forward() * s.cm(120.0f)}};
    for (const auto& move : moves) {
        Instance a(lib, h, rig);
        for (int i = 0; i < 4; ++i) a.goal(uint32_t(goals[i]), a.at(bones[i]) + move[i]);
        a.solve();
        out.pose(s, a.pose, kBones);
        CHECK(lib.api->ik_destroy(lib.ctx, a.handle) == AGES_OK);
    }
}

// The full-body solver of a hand-written rig and of an auto-created one.
void full_body(const ages_space& space, Values& out)
{
    Lib lib(space);
    const Humanoid h(lib.space());
    h.add_to(lib, kSourceSkeleton);
    const HumanoidRig rig(lib.space(), h);
    rig.add_to(lib, kSourceRig, kSourceSkeleton);
    const int32_t written[4] = {kLeftHand, kRightHand, kLeftFoot, kRightFoot};
    solve(lib, h, kSourceRig, written, out);

    ages_rig_auto_result result = {};
    result.size = sizeof result;
    result.version = AGES_RIG_AUTO_RESULT_VERSION;
    Blob blob;
    const ages_writer writer = blob.writer();
    CHECK(lib.api->rig_auto_create(lib.ctx, kSourceSkeleton, &result, &writer) == AGES_OK);
    lib.add(kAutoRig, blob);
    out.add(float(result.template_index));
    out.add(result.score);
    const char* const names[4] = {"LeftHandIK", "RightHandIK", "LeftFootIK", "RightFootIK"};
    int32_t created[4];
    for (int i = 0; i < 4; ++i)
        CHECK(lib.api->rig_find(lib.ctx, kAutoRig, 0, ages_name_id(names[i]), &created[i]) == AGES_OK);
    solve(lib, h, kAutoRig, created, out);
}

void limb(const ages_space& space, Values& out)
{
    Lib lib(space);
    const Space s = lib.space();
    const Humanoid h(s);
    HumanoidRig rig(s, h);
    ages_limb_solver_settings settings = {};
    settings.size = sizeof settings;
    settings.version = AGES_LIMB_SOLVER_SETTINGS_VERSION;
    settings.start_bone = h.find("thigh_l");
    settings.end_bone = h.find("foot_l");
    settings.goal = kLeftFoot;
    settings.reach_precision = s.cm(0.001f);
    const ages_vec3 right = s.right();  // bind rotations are identity: the knee's side axis
    settings.hinge_axis = fabsf(right.x) > 0.5f ? AGES_BONE_AXIS_X
                          : fabsf(right.y) > 0.5f ? AGES_BONE_AXIS_Y
                                                  : AGES_BONE_AXIS_Z;
    settings.max_iterations = 12;
    settings.min_rotation_angle = Space::deg(15.0f);
    settings.average_pull = 1;
    settings.pull_distribution = 0.5f;
    settings.reach_step_alpha = 0.7f;
    settings.twist_forward_axis = AGES_BONE_AXIS_Y;
    rig.solver = {AGES_IK_SOLVER_LIMB, 1, &settings};
    h.add_to(lib, kSourceSkeleton);
    rig.add_to(lib, kSourceRig, kSourceSkeleton);
    for (int step = 0; step < 4; ++step) {
        Instance a(lib, h, kSourceRig);
        a.goal(kLeftFoot, a.at("foot_l") + (s.up() * float(8 + 6 * step) + s.forward() * float(-12 + 9 * step)) *
                                               s.cm(1.0f));
        a.solve();
        out.pose(s, a.pose, kBones);
        CHECK(lib.api->ik_destroy(lib.ctx, a.handle) == AGES_OK);
    }
}

}  // namespace

int main()
{
    static Values reference, other;
    // The three spaces of the design, and the first in metres to tell units apart.
    ages_space metres = space_z_up_lh_cm();
    metres.meters_per_unit = 1.0f;
    const ages_space spaces[] = {space_z_up_lh_cm(), space_y_up_lh_m(), space_y_up_rh_m(), metres};
    const struct {
        const char* name;
        void (*run)(const ages_space&, Values&);
    } scenes[] = {{"identity retarget", identity_retarget},
                  {"auto-mapped A to B", mapped_retarget},
                  {"every stateful op", every_op},
                  {"full body", full_body},
                  {"limb", limb}};
    bool ok = true;
    for (const auto& scene : scenes) {
        reference.count = 0;
        scene.run(spaces[0], reference);
        float worst = 0.0f;
        for (int i = 1; i < 4; ++i) {
            other.count = 0;
            scene.run(spaces[i], other);
            CHECK(other.count == reference.count);
            for (uint32_t k = 0; k < other.count; ++k) {
                const float difference = fabsf(other.data[k] - reference.data[k]);
                if (difference > worst) worst = difference;
            }
        }
        printf("  %s: %u values, worst difference %.2e\n", scene.name, reference.count, double(worst));
        ok = ok && worst <= kTolerance;
    }
    CHECK(ok);
    printf("AGES-PASS retarget_space_invariance\n");
    return 0;
}
