// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The same cases in three host spaces (axes, handedness, units): outputs mapped
// back must agree. DESIGN section 8.
#include <math.h>
#include <stdio.h>

#include "tests/motion_test.hpp"

using namespace motiontest;

namespace {

constexpr uint32_t kBones = 12;
constexpr uint32_t kFrames = 90;

// Runs the inertialization case in `def`; `out` gets every output pose.
void run_inertial(const SpaceDef& def, int32_t method, ages_transform* out)
{
    Library lib(def);
    const Basis basis{def};
    register_skeleton(lib, 1, kBones);
    ages_inertializer_desc d = {};
    d.size = sizeof d;
    d.version = AGES_INERTIALIZER_DESC_VERSION;
    d.skeleton = 1;
    const ages_inertializer_settings settings = inertial_settings(method);
    d.settings = &settings;
    ages_inertializer inst = {};
    CHECK(lib.api->inertializer_create(lib.ctx, &d, &inst) == AGES_OK);
    const uint32_t offset = 0;
    for (uint32_t f = 0; f < kFrames; ++f) {
        const uint32_t clip = f / 25;
        ages_transform pose[kBones];
        for (uint32_t i = 0; i < kBones; ++i) {
            // large moves at each switch so that the velocity clamps are hit
            const float a = float(f) * 0.11f + float(clip) * 2.1f + float(i) * 0.4f;
            ages_transform t = {};
            t.rot = ages::dmath::quat_axis_angle(
                ages::dmath::normalize(ages_vec3{0.2f + 0.1f * float(i % 3), 0.9f, 0.4f}), 1.4f * sinf(a));
            t.pos = ages_vec3{0.3f * sinf(a), 0.2f + 0.1f * cosf(a * 1.3f), 0.4f * cosf(a)};
            t.scale = ages_vec3{1.0f + 0.05f * sinf(a), 1.0f, 1.0f + 0.02f * cosf(a)};
            pose[i] = basis.transform(t);
        }
        if (f && f % 25 == 0) {
            ages_inertialize_request q = {};
            q.inst = inst;
            q.duration = 0.3f;
            q.space = int32_t(clip % 3);
            q.ease = AGES_EASE_CUBIC;
            CHECK(lib.api->inertialize_request(lib.ctx, &q, 1) == AGES_OK);
        }
        ages_transform world = {};
        world.rot = ages::dmath::quat_axis_angle(ages_vec3{0, 1, 0}, 0.03f * float(f) + float(clip));
        world.pos = ages_vec3{0.02f * float(f) + float(clip), 0.0f, 0.5f};
        world.scale = ages_vec3{1, 1, 1};
        world = basis.transform(world);
        ages_inertialize_frame in = {};
        in.size = sizeof in;
        in.version = AGES_INERTIALIZE_FRAME_VERSION;
        in.dt = 1.0f / 60.0f;
        in.instances = &inst;
        in.instance_count = 1;
        in.poses = pose;
        in.pose_offsets = &offset;
        in.world_from_model = &world;
        lib.api->inertialize_range(lib.ctx, &in, 0, 1, 0);
        for (uint32_t i = 0; i < kBones; ++i) out[f * kBones + i] = pose[i];
    }
}

// Largest difference between `got` (in space `def`) and the reference mapped into it.
float compare(const SpaceDef& def, const ages_transform* reference, const ages_transform* got, uint32_t count)
{
    const Basis basis{def};
    float worst = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_transform want = basis.transform(reference[i]);
        worst = fmaxf(worst, ages::dmath::distance(want.pos, got[i].pos) * def.meters_per_unit);
        worst = fmaxf(worst, ages::dmath::distance(want.scale, got[i].scale));
        const ages_quat q = got[i].rot, w = want.rot;
        const float dot = q.x * w.x + q.y * w.y + q.z * w.z + q.w * w.w;
        const float s = dot < 0.0f ? -1.0f : 1.0f;
        worst = fmaxf(worst, fabsf(q.x - s * w.x) + fabsf(q.y - s * w.y) + fabsf(q.z - s * w.z) +
                                 fabsf(q.w - s * w.w));
    }
    return worst;
}

}  // namespace

int main()
{
    static ages_transform reference[kFrames * kBones], got[kFrames * kBones];
    for (int method = 0; method < 2; ++method) {
        run_inertial(kSpaces[1], method, reference);
        for (const SpaceDef& def : kSpaces) {
            run_inertial(def, method, got);
            const float worst = compare(def, reference, got, kFrames * kBones);
            printf("  inertial method %d, %s: %.2g\n", method, def.name, double(worst));
            CHECK(worst < 1.0e-4f);
        }
    }
    puts("space invariance: ok");
    return 0;
}
