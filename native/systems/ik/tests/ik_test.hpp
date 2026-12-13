// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared helpers for the ik tests: a library instance and a procedural humanoid in any host space.
#ifndef AGES_IK_TEST_HPP
#define AGES_IK_TEST_HPP

#include <math.h>

#include "ages/ages_ik.h"
#include "systems/anim/tests/anim_test.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace ik_test {

using namespace anim_test;
using namespace ages::anim::ops;
using ages::anim::Space;
using ages::anim::Transform;

struct Lib {
    AnimHost host;
    const ages_plugin_desc* desc = nullptr;
    const ages_ik_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    explicit Lib(const ages_space& space)
    {
        host.space = space;
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc);
        api = static_cast<const ages_ik_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    }
    ~Lib()
    {
        desc->shutdown(ctx);
        CHECK(host.live == 0);
    }
    Space space() const { return Space(host.space); }
};

enum Bone {
    kRoot, kPelvis, kSpine, kChest, kNeck, kHead,
    kUpperArmL, kLowerArmL, kHandL, kUpperArmR, kLowerArmR, kHandR,
    kThighL, kCalfL, kFootL, kToeL, kThighR, kCalfR, kFootR, kToeR,
    kFingersL = 20,  // 15 bones: finger * 3 + phalanx, finger 0 = thumb
    kFingersR = 35,
    kBoneCount = 50
};
enum Limb { kArmL, kArmR, kLegL, kLegR };

struct Humanoid {
    Space sp;
    int32_t parents[kBoneCount];
    ages_transform ref[kBoneCount];
    ages_ikx_character_desc desc;

    // Metres, T pose, palms down, feet on the ground plane.
    explicit Humanoid(const Space& space) : sp(space)
    {
        auto put = [&](int b, int parent, float r, float u, float f) {
            parents[b] = parent;
            Transform t;
            t.t = sp.from_components(r * (1.0f / sp.meters_per_unit()), u * (1.0f / sp.meters_per_unit()),
                                     f * (1.0f / sp.meters_per_unit()));
            ref[b] = t.to_ages();
        };
        put(kRoot, -1, 0, 0, 0);
        put(kPelvis, kRoot, 0, 0.95f, 0);
        put(kSpine, kPelvis, 0, 1.05f, 0);
        put(kChest, kSpine, 0, 1.30f, 0);
        put(kNeck, kChest, 0, 1.48f, 0);
        put(kHead, kNeck, 0, 1.58f, 0);
        for (int side = 0; side < 2; ++side) {
            const float s = side == 0 ? -1.0f : 1.0f;
            const int arm = side == 0 ? kUpperArmL : kUpperArmR;
            put(arm, kChest, s * 0.18f, 1.43f, 0);
            put(arm + 1, arm, s * 0.46f, 1.43f, -0.02f);
            put(arm + 2, arm + 1, s * 0.71f, 1.43f, 0);
            const int leg = side == 0 ? kThighL : kThighR;
            put(leg, kPelvis, s * 0.10f, 0.92f, 0);
            put(leg + 1, leg, s * 0.10f, 0.50f, 0.14f);
            put(leg + 2, leg + 1, s * 0.10f, 0.09f, 0);
            put(leg + 3, leg + 2, s * 0.10f, 0.02f, 0.12f);
            const int base = side == 0 ? kFingersL : kFingersR;
            const int hand = arm + 2;
            const float spread[5] = {0.0f, 0.03f, 0.01f, -0.01f, -0.03f};
            const float seg[3] = {0.045f, 0.025f, 0.02f};
            for (int f = 0; f < 5; ++f) {
                int prev = hand;
                for (int j = 0; j < 3; ++j) {
                    const int b = base + f * 3 + j;
                    float r, fw;
                    if (f == 0) {  // thumb: out and forward
                        r = 0.73f + 0.025f * float(j + 0) + (j > 0 ? 0.0f : 0.0f);
                        r = 0.03f + 0.02f * float(j);
                        fw = 0.04f + 0.035f * float(j);
                        put(b, prev, s * (0.71f + r), 1.42f, fw);
                    } else {
                        float reach = 0.08f;
                        for (int k = 0; k < j; ++k) reach += seg[k];
                        put(b, prev, s * (0.71f + reach), 1.43f, spread[f]);
                    }
                    prev = b;
                }
            }
        }
        memset(&desc, 0, sizeof desc);
        desc.size = sizeof desc;
        desc.version = AGES_IKX_CHARACTER_DESC_VERSION;
        desc.bone_count = kBoneCount;
        desc.parents = parents;
        desc.ref_pose = ref;
        desc.pelvis_bone = kPelvis;
        desc.limb_count = 4;
        desc.limbs[kArmL] = {kUpperArmL, kLowerArmL, kHandL, 0, {}, 0};
        desc.limbs[kArmR] = {kUpperArmR, kLowerArmR, kHandR, 0, {}, 0};
        desc.limbs[kLegL] = {kThighL, kCalfL, kFootL, AGES_IKX_LIMB_LEG, {}, 0};
        desc.limbs[kLegR] = {kThighR, kCalfR, kFootR, AGES_IKX_LIMB_LEG, {}, 0};
        desc.hand_count = 2;
        for (int h = 0; h < 2; ++h) {
            desc.hands[h].limb = h;
            const int base = h == 0 ? kFingersL : kFingersR;
            for (int i = 0; i < 15; ++i) desc.hands[h].fingers[i] = base + i;
            desc.hands[h].palm_normal = sp.up() * -1.0f;
        }
        desc.foot_count = 2;
        desc.feet[0] = {kLegL, kToeL, 0.0f, 0.0f};
        desc.feet[1] = {kLegR, kToeR, 0.0f, 0.0f};
        desc.aim_count = 1;
        desc.aims[0].bones[0] = kNeck;
        desc.aims[0].bones[1] = kHead;
        desc.aims[0].bones[2] = desc.aims[0].bones[3] = -1;
        desc.aims[0].weights[0] = 0.4f;
        desc.aims[0].weights[1] = 0.6f;
        desc.aims[0].axis = sp.forward();
        desc.aims[0].max_angle = ages::anim::deg_to_rad(80.0f);
        const int32_t fb[] = {kPelvis, kSpine, kChest, kNeck, kHead, kUpperArmL, kLowerArmL, kHandL, kUpperArmR,
                              kLowerArmR, kHandR, kThighL, kCalfL, kFootL, kThighR, kCalfR, kFootR};
        desc.fbik_bone_count = sizeof(fb) / sizeof(fb[0]);
        for (uint32_t i = 0; i < desc.fbik_bone_count; ++i) desc.fbik_bones[i] = fb[i];
    }

    ages_vec3 at(int bone) const { return ref[bone].pos; }
    ages_vec3 pos(float right, float up, float fwd) const
    {
        const float k = 1.0f / sp.meters_per_unit();
        return sp.from_components(right * k, up * k, fwd * k);
    }
    float m(float meters) const { return meters / sp.meters_per_unit(); }
};

// One character, one frame.
struct Frame {
    Lib& lib;
    ages_ikx_character h = {};
    ages_transform pose[kBoneCount];
    ages_ikx_goal goals[16];
    ages_ikx_result results[16];
    uint32_t goal_count = 0;

    Frame(Lib& l, const Humanoid& hum) : lib(l)
    {
        CHECK(lib.api->character_create(lib.ctx, &hum.desc, &h) == AGES_OK);
        memcpy(pose, hum.ref, sizeof pose);
        memset(goals, 0, sizeof goals);
        memset(results, 0, sizeof results);
    }
    ~Frame() { lib.api->character_destroy(lib.ctx, h); }

    ages_ikx_goal& add(uint32_t kind, uint32_t index)
    {
        ages_ikx_goal& g = goals[goal_count++];
        g = {};
        g.kind = kind;
        g.index = index;
        g.weight = 1.0f;
        g.rotation = ages::anim::quat_identity();
        return g;
    }
    void reset_pose(const Humanoid& hum) { memcpy(pose, hum.ref, sizeof pose); }
    void solve(float dt = 0.0f)
    {
        const uint32_t offset = 0, goff = 0;
        ages_ikx_frame f = {};
        f.size = sizeof f;
        f.version = AGES_IKX_FRAME_VERSION;
        f.delta_time = dt;
        f.characters = &h;
        f.count = 1;
        f.poses = pose;
        f.pose_offsets = &offset;
        f.goals = goals;
        f.goal_offsets = &goff;
        f.goal_counts = &goal_count;
        f.results = results;
        lib.api->solve_range(lib.ctx, &f, 0, 1, 0);
    }
    ages_vec3 p(int bone) const { return pose[bone].pos; }
};

inline float dist(ages_vec3 a, ages_vec3 b) { return ages::dmath::length(a - b); }

}  // namespace ik_test

#endif
