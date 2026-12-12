// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Unit tests of the inertialization and dead-blending core.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "epic/blend_ease.hpp"
#include "epic/inertial/inertialization.hpp"
#include "src/mathx.hpp"

using namespace ages;
using namespace ages::motion;
using namespace ages::motion::inertial;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #cond); \
            exit(1);                                                         \
        }                                                                    \
    } while (0)

namespace {

constexpr uint32_t kBones = 5;
constexpr uint32_t kCurves = 2;

struct Inst {
    float scale[kBones];
    uint8_t filtered[kBones] = {};
    uint8_t is_root[kBones] = {1};
    Config config = {};
    State state = {};
    Buffers buffers = {};
    uint8_t* block = nullptr;

    explicit Inst(uint32_t method)
    {
        for (uint32_t i = 0; i < kBones; ++i) scale[i] = 1.0f;
        config.bone_count = kBones;
        config.curve_count = kCurves;
        config.method = method;
        config.default_duration = 0.25f;
        config.half_life = 1.0f;
        config.half_life_min = 0.05f;
        config.half_life_max = 1.0f;
        config.max_translation_velocity = 5.0f;
        config.max_rotation_velocity = dmath::kTwoPi;
        config.max_scale_velocity = 4.0f;
        config.max_curve_velocity = 100.0f;
        config.blend_time_multiplier = 1.0f;
        config.translation_epsilon = 1.0e-6f;
        config.bone_scale = scale;
        config.filtered = filtered;
        config.is_root = is_root;
        const uint64_t size = bind(config, nullptr, nullptr);
        block = static_cast<uint8_t*>(malloc(size));  // 16-byte aligned on 64-bit targets
        memset(block, 0, size);
        bind(config, block, &buffers);
    }
    ~Inst() { free(block); }
};

struct Pose {
    ages_transform bones[kBones];
    float curves[kCurves];
};

Pose make_pose(float phase)
{
    Pose p = {};
    for (uint32_t i = 0; i < kBones; ++i) {
        const float a = phase + float(i) * 0.37f;
        p.bones[i].rot = dmath::quat_axis_angle(dmath::normalize(ages_vec3{0.3f, 0.5f, 0.8f}), dmath::sin(a));
        p.bones[i].pos = ages_vec3{0.2f * dmath::cos(a), 0.1f * float(i), 0.3f * dmath::sin(a)};
        p.bones[i].scale = ages_vec3{1.0f + 0.1f * dmath::sin(a), 1.0f, 1.0f};
    }
    p.curves[0] = dmath::sin(phase);
    p.curves[1] = phase * 0.1f;
    return p;
}

float pose_error(const Pose& a, const Pose& b)
{
    float e = 0.0f;
    for (uint32_t i = 0; i < kBones; ++i) {
        e = mathx::maxf(e, dmath::distance(a.bones[i].pos, b.bones[i].pos));
        e = mathx::maxf(e, dmath::distance(a.bones[i].scale, b.bones[i].scale));
        const ages_quat q = mathx::quat_near(a.bones[i].rot, b.bones[i].rot);
        e = mathx::maxf(e, fabsf(q.x - b.bones[i].rot.x) + fabsf(q.y - b.bones[i].rot.y) +
                               fabsf(q.z - b.bones[i].rot.z) + fabsf(q.w - b.bones[i].rot.w));
    }
    for (uint32_t i = 0; i < kCurves; ++i) e = mathx::maxf(e, fabsf(a.curves[i] - b.curves[i]));
    return e;
}

Pose step(Inst& inst, const Pose& target, float dt, bool* blending = nullptr, bool reset = false,
          const ages_transform* world = nullptr)
{
    Pose out = target;
    const ages_transform identity = mathx::transform_identity();
    const bool b = evaluate(inst.config, inst.state, inst.buffers, dt, reset, out.bones, out.curves,
                            world ? *world : identity);
    if (blending) *blending = b;
    return out;
}

void test_maths()
{
    for (float x = -10.0f; x < 10.0f; x += 0.01f)
        CHECK(fabsf(mathx::exp(x) - expf(x)) <= 3.0e-6f * expf(x));
    for (float x = 0.001f; x < 1000.0f; x *= 1.07f) CHECK(fabsf(mathx::log(x) - logf(x)) <= 3.0e-6f);
    for (int e = 0; e <= 13; ++e) {
        CHECK(fabsf(blend_ease(0.0f, e)) < 1.0e-3f);
        CHECK(fabsf(blend_ease(1.0f, e) - 1.0f) < 1.0e-5f);
    }
    CHECK(fabsf(blend_ease(0.25f, AGES_EASE_CUBIC) - 0.15625f) < 1.0e-6f);
    CHECK(fabsf(blend_ease(0.25f, AGES_EASE_QUAD_IN_OUT) - 0.125f) < 1.0e-5f);
}

void test_quintic()
{
    const float x0s[] = {1.0f, -2.5f, 0.001f, 40.0f};
    const float v0s[] = {0.0f, -1.0f, -100.0f, 3.0f};
    for (float x0 : x0s) {
        for (float v0 : v0s) {
            const float v = x0 < 0.0f ? -v0 : v0;  // v0 < 0 heads towards zero
            const float t1 = 0.4f;
            CHECK(fabsf(inertial_float(x0, v, 0.0f, t1, 1.0e-4f) - x0) <= 1.0e-5f * fabsf(x0));
            CHECK(inertial_float(x0, v, t1, t1, 1.0e-4f) == 0.0f);
            // the t1 clamp: never past -5 x0 / v0
            if (v0 < 0.0f) CHECK(inertial_float(x0, v, -5.0f * fabsf(x0) / v0, t1, 1.0e-4f) == 0.0f);
            float last = fabsf(x0);
            for (float t = 0.0f; t <= t1; t += 0.001f) {
                const float x = inertial_float(x0, v, t, t1, 1.0e-4f);
                CHECK(x * x0 >= -1.0e-4f * x0 * x0);             // no overshoot
                CHECK(fabsf(x) <= last + 1.0e-4f * fabsf(x0));   // never away from zero
                last = fabsf(x);
            }
        }
    }
    // the a0 clamp: with no velocity the ideal a0 is negative, so it is 0 and
    // the curve starts flat
    const float early = inertial_float(1.0f, 0.0f, 0.001f, 1.0f, 1.0e-4f);
    CHECK(1.0f - early < 2.0e-5f);
}

void test_switch(uint32_t method, const char* name)
{
    Inst inst(method);
    const float dt = 1.0f / 60.0f;
    Pose prev = {};
    for (int f = 0; f < 4; ++f) prev = step(inst, make_pose(0.3f + 0.01f * float(f)), dt);

    // switch: the first output equals the previous one
    request(inst.config, inst.state, inst.buffers, 0.3f, kSpaceLocal, -1, nullptr);
    bool blending = false;
    const Pose first = step(inst, make_pose(2.4f), 0.0f, &blending);
    CHECK(blending);
    const float e0 = pose_error(first, prev);
    CHECK(e0 <= 1.0e-5f);

    // and it reaches the target at `duration`
    Pose out = first;
    float t = 0.0f, max_jump = 0.0f;
    Pose last = first;
    while (t < 0.3f - 1.0e-4f) {
        t += dt;
        out = step(inst, make_pose(2.4f + t), dt, &blending);
        max_jump = mathx::maxf(max_jump, pose_error(out, last));
        last = out;
    }
    CHECK(pose_error(out, make_pose(2.4f + t)) <= 1.0e-4f);
    CHECK(!blending);
    printf("  %s: first-frame error %.2g, largest frame step %.3f of a %.3f switch\n", name, double(e0),
           double(max_jump), double(pose_error(make_pose(2.4f), prev)));
    CHECK(max_jump < 0.6f * pose_error(make_pose(2.4f), prev));
}

void test_requests()
{
    // shortest wins, durations merge per bone, filtered bones pass through
    Inst inst(kMethodInertialize);
    inst.filtered[3] = 1;
    step(inst, make_pose(0.0f), 0.016f);
    step(inst, make_pose(0.0f), 0.016f);
    float slow[kBones] = {1, 4, 1, 1, 0};
    request(inst.config, inst.state, inst.buffers, 1.0f, kSpaceLocal, -1, nullptr);
    request(inst.config, inst.state, inst.buffers, 0.2f, kSpaceLocal, -1, slow);
    const Pose out = step(inst, make_pose(1.5f), 0.016f);
    CHECK(fabsf(inst.state.duration - 0.2f) < 1.0e-6f);
    CHECK(fabsf(inst.buffers.duration[0] - 0.2f) < 1.0e-6f);
    CHECK(fabsf(inst.buffers.duration[1] - 0.8f) < 1.0e-6f);  // min(1.0, 0.2 * 4)
    CHECK(inst.buffers.duration[4] == 0.0f);
    const Pose target = make_pose(1.5f);
    CHECK(memcmp(&out.bones[3].pos, &target.bones[3].pos, sizeof(ages_vec3)) == 0);
    CHECK(dmath::distance(out.bones[4].pos, make_pose(1.5f).bones[4].pos) < 1.0e-6f);

    // interruptions: the second one in a row loses the remaining time
    request(inst.config, inst.state, inst.buffers, 0.3f, kSpaceLocal, -1, nullptr);
    step(inst, make_pose(2.0f), 0.016f);
    CHECK(inst.state.deficit > 0.0f);
    request(inst.config, inst.state, inst.buffers, 0.3f, kSpaceLocal, -1, nullptr);
    step(inst, make_pose(3.0f), 0.016f);
    CHECK(inst.state.duration < 0.3f - 0.2f);

    // reset drops the blend and the history
    bool blending = true;
    const Pose after = step(inst, make_pose(0.5f), 0.016f, &blending, true);
    CHECK(!blending && pose_error(after, make_pose(0.5f)) == 0.0f);
    CHECK(inst.state.history == 1);
}

void test_spaces()
{
    // The character teleports and turns between frames; in WORLD space the root
    // keeps its world transform on the first frame.
    for (uint32_t method = 0; method < 2; ++method) {
        Inst inst(method);
        const Pose a = make_pose(0.2f);
        ages_transform w0 = mathx::transform_identity();
        step(inst, a, 0.016f, nullptr, false, &w0);
        step(inst, a, 0.016f, nullptr, false, &w0);
        ages_transform w1 = w0;
        w1.pos = ages_vec3{1.0f, 0.5f, -2.0f};
        w1.rot = dmath::quat_axis_angle(ages_vec3{0.0f, 1.0f, 0.0f}, 1.2f);
        for (int space = 1; space <= 2; ++space) {
            Inst fresh(method);
            step(fresh, a, 0.016f, nullptr, false, &w0);
            step(fresh, a, 0.016f, nullptr, false, &w0);
            request(fresh.config, fresh.state, fresh.buffers, 0.3f, space, -1, nullptr);
            const Pose out = step(fresh, a, 0.0f, nullptr, false, &w1);
            const ages_transform before = dmath::transform_compose(w0, a.bones[0]);
            const ages_transform now = dmath::transform_compose(w1, out.bones[0]);
            CHECK(fabsf(fabsf(mathx::quat_dot(before.rot, now.rot)) - 1.0f) < 1.0e-5f);
            if (space == kSpaceWorld) CHECK(dmath::distance(before.pos, now.pos) < 1.0e-5f);
            CHECK(dmath::distance(out.bones[2].pos, a.bones[2].pos) < 1.0e-6f);
        }
    }
}

void test_dead_decay()
{
    Inst inst(kMethodDeadBlend);
    Pose p = make_pose(0.0f);
    p.curves[0] = 0.0f;
    step(inst, p, 0.1f);
    p.bones[1].pos.x += 0.1f;  // 1 unit/s
    p.curves[0] = 0.5f;        // 5 /s
    step(inst, p, 0.1f);
    // target far ahead of the motion: half-life clamps to the maximum; behind: minimum
    Pose target = p;
    target.bones[1].pos.x += 10.0f;
    target.bones[2].pos = dmath::add(target.bones[2].pos, ages_vec3{0.0f, 1.0f, 0.0f});
    request(inst.config, inst.state, inst.buffers, 0.5f, kSpaceLocal, -1, nullptr);
    step(inst, target, 0.0f);
    CHECK(inst.buffers.dead[1].translation_half_life.x == 1.0f);
    target.bones[1].pos.x -= 20.0f;
    Inst back(kMethodDeadBlend);
    Pose q = make_pose(0.0f);
    step(back, q, 0.1f);
    q.bones[1].pos.x += 0.1f;
    step(back, q, 0.1f);
    Pose behind = q;
    behind.bones[1].pos.x -= 5.0f;
    request(back.config, back.state, back.buffers, 0.5f, kSpaceLocal, -1, nullptr);
    step(back, behind, 0.0f);
    CHECK(back.buffers.dead[1].translation_half_life.x == 0.05f);

    // extrapolation against the 5.9 formula
    const float t = 0.1f;
    const Pose out = step(inst, p, t);
    const float c = mathx::kLn2 / inst.buffers.dead[1].translation_half_life.x;
    const float expected = p.bones[1].pos.x + (1.0f / c) * (1.0f - inv_exp_approx(c * t));
    const float alpha = 1.0f - t / 0.5f;
    CHECK(fabsf(out.bones[1].pos.x - mathx::lerpf(p.bones[1].pos.x, expected, alpha)) < 1.0e-4f);

    // velocity clamp
    Inst fast(kMethodDeadBlend);
    Pose r = make_pose(0.0f);
    step(fast, r, 0.01f);
    r.bones[1].pos.x += 1.0f;  // 100 units/s
    step(fast, r, 0.01f);
    request(fast.config, fast.state, fast.buffers, 0.5f, kSpaceLocal, -1, nullptr);
    step(fast, make_pose(1.0f), 0.0f);
    CHECK(fabsf(dmath::length(fast.buffers.dead[1].translation_velocity) - 5.0f) < 1.0e-4f);
}

}  // namespace

int main()
{
    test_maths();
    test_quintic();
    test_switch(kMethodInertialize, "inertialize");
    test_switch(kMethodDeadBlend, "dead blend");
    test_requests();
    test_spaces();
    test_dead_decay();
    puts("inertialization: ok");
    return 0;
}
