// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Retargeter cooking, the op stack, retarget instances and their state.
#include "tests/retarget_scene.hpp"

using namespace rt_test;

namespace {

/* ---- tests ------------------------------------------------------------------- */
void setup(Lib& lib, const Humanoid& source, const Humanoid& target, const Stack& stack)
{
    add_rigs(lib, source, target);
    Blob blob;
    stack.cook(lib, blob);
    lib.add(kRetargeter, blob);
}

// The same skeleton and rig on both sides reproduces the source pose.
void test_identity(const ages_space& space, bool with_ik)
{
    Lib lib(space);
    const Space s = lib.space();
    const Humanoid h(s);
    Stack stack(h, h);
    stack.ops[2].enabled = with_ik ? 1 : 0;
    stack.ops[2].lod_threshold = 0;
    setup(lib, h, h, stack);
    Run run(lib, 1);
    float worst = 0.0f, worst_rotation = 0.0f;
    for (int frame = 0; frame < 4; ++frame) {
        walk_pose(s, h, float(frame), run.source);
        run.run();
        for (uint32_t b = 0; b < kBones; ++b) {
            worst = fmaxf(worst, distance(run.source[b].pos, run.target[b].pos));
            const ages_quat q = run.source[b].rot, r = run.target[b].rot;
            worst_rotation = fmaxf(worst_rotation, 1.0f - fabsf(q.x * r.x + q.y * r.y + q.z * r.z + q.w * r.w));
        }
    }
    const float metres = worst * space.meters_per_unit;
    printf("  identity%s: worst position %.3g m, rotation 1-|dot| %.3g\n", with_ik ? " with IK" : "", metres,
           worst_rotation);
    CHECK(metres <= 1.0e-5f);
    CHECK(worst_rotation <= 1.0e-6f);
    // Curves: copied, then remapped.
    CHECK(run.target_curve_counts[0] == 3);
    CHECK(run.target_curves[2].name_id == kRemappedCurve && run.target_curves[2].value == 3.5f);
}

// A source in an A pose onto a 1.3 times taller target bound in a T pose.
void test_proportions(const ages_space& space)
{
    Lib lib(space);
    const Space s = lib.space();
    const Humanoid a(s, 1.0f, Space::deg(45.0f)), b(s, 1.3f, 0.0f, "npc_");
    setup_auto_mapped(lib, a, b);

    Run run(lib, 1);
    float worst_height = 0.0f, worst_angle = 0.0f;
    for (int frame = 0; frame < 4; ++frame) {
        walk_pose(s, a, float(frame) * 1.7f, run.source);
        run.run();
        for (const char* foot : {"foot_l", "foot_r"}) {
            const float error = s.vertical(run.target[b.find(foot)].pos) - s.vertical(b.model[b.find(foot)].t);
            worst_height = fmaxf(worst_height, fabsf(error));
        }
        const char* const chains[5][2] = {{"upperarm_l", "hand_l"},
                                          {"upperarm_r", "hand_r"},
                                          {"thigh_l", "foot_l"},
                                          {"thigh_r", "foot_r"},
                                          {"spine_01", "spine_03"}};
        for (const auto& c : chains) {
            const ages_vec3 from = run.source[a.find(c[1])].pos - run.source[a.find(c[0])].pos;
            const ages_vec3 to = run.target[b.find(c[1])].pos - run.target[b.find(c[0])].pos;
            worst_angle = fmaxf(worst_angle, angle_between_deg(from, to));
        }
    }
    const float height_cm = worst_height * space.meters_per_unit * 100.0f;
    printf("  A to B: worst foot height error %.4f cm, chain direction error %.3f deg\n", height_cm, worst_angle);
    CHECK(height_cm <= 1.0f);
    CHECK(worst_angle <= 5.0f);
    // The taller target's pelvis sits proportionally higher and travels proportionally far.
    const ages_vec3 moved = run.target[b.find("pelvis")].pos - b.model[b.find("pelvis")].t;
    CHECK(fabsf(s.component(moved, AGES_AXIS_FORWARD) / s.cm(40.0f) - 1.3f) < 0.01f);

    // LOD 2 skips Run IK and its children; ops can be switched off per instance.
    ages_transform full[kBones];
    memcpy(full, run.target, sizeof full);
    CHECK(lib.api->retarget_set_param(lib.ctx, run.handles[0], 0, AGES_RETARGET_PARAM_LOD, 2.0f) == AGES_OK);
    run.run();
    CHECK(distance(full[b.find("foot_l")].pos, run.target[b.find("foot_l")].pos) > 0.0f);
    CHECK(lib.api->retarget_set_param(lib.ctx, run.handles[0], 0, AGES_RETARGET_PARAM_OP_ENABLED, 0.0f) == AGES_OK);
    run.run();
    CHECK(distance(run.target[b.find("pelvis")].pos, b.model[b.find("pelvis")].t) < s.cm(0.01f));
    CHECK(lib.api->retarget_set_param(lib.ctx, run.handles[0], 6, AGES_RETARGET_PARAM_OP_ENABLED, 0.0f) ==
          AGES_ERR_NOT_FOUND);
    CHECK(lib.api->retarget_set_param(lib.ctx, run.handles[0], 1, AGES_RETARGET_PARAM_OP_ALPHA, 0.5f) ==
          AGES_ERR_UNSUPPORTED);
    CHECK(lib.api->retarget_set_param(lib.ctx, run.handles[0], 0, AGES_RETARGET_PARAM_SOURCE_SCALE, 2.0f) ==
          AGES_ERR_UNSUPPORTED);

    // Referenced rigs stay registered.
    CHECK(lib.api->asset_unregister(lib.ctx, kSourceRig) == AGES_ERR_STATE);
    CHECK(lib.api->asset_unregister(lib.ctx, kRetargeter) == AGES_ERR_STATE);
    CHECK(lib.api->retarget_destroy(lib.ctx, run.handles[0]) == AGES_OK);
    CHECK(lib.api->retarget_destroy(lib.ctx, run.handles[0]) == AGES_ERR_INVALID_HANDLE);
    CHECK(lib.api->asset_unregister(lib.ctx, kRetargeter) == AGES_OK);
    CHECK(lib.api->asset_unregister(lib.ctx, kSourceRig) == AGES_OK);
}

void test_state(const ages_space& space)
{
    Lib lib(space);
    const Space s = lib.space();
    const Humanoid a(s), b(s, 1.3f);
    const Stack stack(a, b);
    setup(lib, a, b, stack);
    Run run(lib, 2);
    for (int frame = 0; frame < 3; ++frame) {
        walk_pose(s, a, float(frame), run.source);
        walk_pose(s, a, float(frame) + 2.0f, run.source + kBones);
        run.run();
    }
    CHECK(lib.api->retarget_set_param(lib.ctx, run.handles[1], 0, AGES_RETARGET_PARAM_OP_ENABLED, 0.0f) == AGES_OK);

    Blob state;
    ages_writer writer = state.writer();
    CHECK(lib.desc->state_save(lib.ctx, &writer) == AGES_OK);
    Lib other(space);
    CHECK(other.desc->state_load(other.ctx, state.data, state.size) == AGES_ERR_NOT_FOUND);  // no assets yet
    setup(other, a, b, stack);
    CHECK(other.desc->state_load(other.ctx, state.data, state.size) == AGES_OK);
    Blob again;
    writer = again.writer();
    CHECK(other.desc->state_save(other.ctx, &writer) == AGES_OK);
    CHECK(again.size == state.size && memcmp(again.data, state.data, state.size) == 0);

    Run continued(other, 2, false);
    memcpy(continued.handles, run.handles, sizeof run.handles);
    memcpy(continued.source, run.source, sizeof run.source);
    run.run();
    continued.run();
    CHECK(memcmp(run.target, continued.target, sizeof run.target) == 0);

    state.data[state.size - 3] ^= 0x40;
    CHECK(other.desc->state_load(other.ctx, state.data, state.size) < 0);
    int64_t instances = -1;
    CHECK(other.desc->query(other.ctx, "retarget_instances", &instances) == AGES_OK && instances == 0);
}

void test_corrupt_retargeters(const ages_space& space)
{
    Lib lib(space);
    const Space s = lib.space();
    const Humanoid a(s), b(s, 1.3f);
    add_rigs(lib, a, b);
    Blob blob;
    Stack(a, b).cook(lib, blob);

    uint8_t* copy = static_cast<uint8_t*>(malloc(blob.size));
    uint32_t seed = 54321, accepted = 0;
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
    printf("  corrupt retargeters: %u of 4000 mutations were still valid\n", accepted);
}

}  // namespace

int main()
{
    const ages_space spaces[] = {space_z_up_lh_cm(), space_y_up_lh_m(), space_y_up_rh_m()};
    for (const ages_space& space : spaces) {
        test_identity(space, false);
        test_identity(space, true);
        test_proportions(space);
        test_state(space);
    }
    test_corrupt_retargeters(spaces[0]);
    printf("AGES-PASS retarget_ops\n");
    return 0;
}
