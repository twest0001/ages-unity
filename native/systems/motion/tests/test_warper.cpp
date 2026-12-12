// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Root-motion warping through the C ABI, in all three host spaces.
#include <initializer_list>
#include <math.h>
#include <stdio.h>

#include "tests/mm_content.hpp"

using namespace motiontest;

namespace {

constexpr float kDt = 1.0f / 30.0f;
constexpr float kStart = 0.5f, kEnd = 1.5f;
constexpr uint32_t kTargetName = 4242;
constexpr ages_asset_id kClip = 500;
constexpr int kFrames = 60;  // the 2 s clip
constexpr int kEndFrame = 45;
constexpr float kDegree = kTau / 360.0f;

// A pose on the ground plane in data space: metres and a yaw that turns right.
struct Place {
    float right, forward, yaw;
};

struct Case {
    uint32_t gait;
    Place target;
    uint32_t flags = 0;  // AGES_WARP_FLAG_*, 0 = default
    int32_t mode = AGES_WARP_MODE_SKEW;
    float third = 0.0f, rate = 0.0f;
    uint32_t target_flags = 0;
    Place drift = {0, 0, 0};  // the target moves this much per second
    float weight = 1.0f;
    bool has_target = true;
};

struct Frame {
    Place at;  // the character after the frame
    float up;
    ages_transform delta;
};
struct Trace {
    Frame frames[kFrames];
};

float yaw_of(const Basis& basis, ages_quat q)
{
    const ages_vec3 f = dmath::quat_rotate(q, basis.dir(ages_vec3{0, 0, 1}));
    return dmath::atan2(dmath::dot(f, basis.dir(ages_vec3{1, 0, 0})), dmath::dot(f, basis.dir(ages_vec3{0, 0, 1})));
}

// The clip's own root motion over one frame (constant velocity and turn).
ages_transform clip_delta(const Gait& g)
{
    ages_transform d = {};
    const float a = g.turn * kDt;
    float s, c;
    dmath::sincos(a, &s, &c);
    d.pos = ages_vec3{g.right * kDt, 0.0f, g.forward * kDt};
    if (g.turn != 0.0f) {
        d.pos.x = (g.right * s + g.forward * (1.0f - c)) / g.turn;
        d.pos.z = (-g.right * (1.0f - c) + g.forward * s) / g.turn;
    }
    d.rot = axis_angle(0, 1, 0, a);
    d.scale = ages_vec3{1, 1, 1};
    return d;
}

struct World {
    Library lib;
    Basis basis;
    ages_warper warper = {};

    explicit World(const Case& c, const SpaceDef& space = kSpaces[1]) : lib(space), basis{space}
    {
        register_rig(lib, basis);
        ages_clip_event e = {};
        e.start_time = kStart;
        e.end_time = kEnd;
        e.kind = AGES_CLIP_EVENT_WARP;
        e.name_id = kTargetName;
        e.params[0] = float(c.mode);
        e.params[1] = float(c.flags);
        e.params[2] = c.third;
        e.params[3] = c.rate;
        ClipSpec spec;
        spec.gait = kGaits[c.gait];
        spec.cycles = uint32_t(2.0f / spec.gait.period + 0.5f);
        spec.flags = 0;
        spec.events = &e;
        spec.event_count = 1;
        register_clip(lib, basis, kClip, spec);
        ages_warper_desc d = {};
        d.size = sizeof d;
        d.version = AGES_WARPER_DESC_VERSION;
        CHECK(lib.api->warper_create(lib.ctx, &d, &warper) == AGES_OK);
    }
};

// Plays frames [first, last), moving the character by the warper's output.
void play(World& w, const Case& c, Trace* trace, int first, int last, ages_transform* world)
{
    for (int i = first; i < last; ++i) {
        const float now = float(i + 1) * kDt;
        ages_warp_target target = {};
        target.name_id = kTargetName;
        target.flags = c.target_flags;
        ages_transform goal = {};
        const Place p = {c.target.right + c.drift.right * now, c.target.forward + c.drift.forward * now,
                         c.target.yaw + c.drift.yaw * now};
        goal.pos = ages_vec3{p.right, 0.0f, p.forward};
        goal.rot = axis_angle(0, 1, 0, p.yaw);
        goal.scale = ages_vec3{1, 1, 1};
        target.world = w.basis.transform(goal);

        ages_warp_input in = {};
        in.world_from_model = *world;
        in.root_motion = w.basis.transform(clip_delta(kGaits[c.gait]));
        in.clip = kClip;
        in.prev_time = float(i) * kDt;
        in.time = now;
        in.weight = c.weight;
        in.play_rate = 1.0f;
        in.targets = &target;
        in.target_count = c.has_target ? 1u : 0u;

        ages_transform out = {};
        ages_warp_frame f = {};
        f.size = sizeof f;
        f.version = AGES_WARP_FRAME_VERSION;
        f.dt = kDt;
        f.instances = &w.warper;
        f.instance_count = 1;
        f.inputs = &in;
        f.root_motion_out = &out;
        w.lib.api->warp_range(w.lib.ctx, &f, 0, 1, 0);

        world->pos = dmath::add(world->pos, dmath::quat_rotate(world->rot, out.pos));
        world->rot = dmath::quat_normalize(dmath::quat_mul(world->rot, out.rot));

        const float unit = w.basis.def.meters_per_unit;
        Frame& frame = trace->frames[i];
        frame.at.right = dmath::dot(world->pos, w.basis.dir(ages_vec3{1, 0, 0})) * unit;
        frame.at.forward = dmath::dot(world->pos, w.basis.dir(ages_vec3{0, 0, 1})) * unit;
        frame.at.yaw = yaw_of(w.basis, world->rot);
        frame.up = dmath::dot(world->pos, w.basis.dir(ages_vec3{0, 1, 0})) * unit;
        frame.delta = out;
    }
}

ages_transform origin()
{
    ages_transform t = {};
    t.rot = dmath::quat_identity();
    t.scale = ages_vec3{1, 1, 1};
    return t;
}

void run(const Case& c, Trace* trace, const SpaceDef& space = kSpaces[1])
{
    World w(c, space);
    ages_transform world = origin();
    play(w, c, trace, 0, kFrames, &world);
}

float angle_error(float a, float b)
{
    float d = fmodf(a - b, kTau);
    if (d > kTau / 2) d -= kTau;
    if (d < -kTau / 2) d += kTau;
    return fabsf(d);
}

// The root reaches the target at the window's end, in every host space, and the
// spaces agree.
void test_reach()
{
    const Case cases[] = {
        {1, {0.8f, 3.0f, 60 * kDegree}},    // walk, off to the right
        {1, {-1.5f, 2.0f, -90 * kDegree}},  // off to the left
        {1, {0.0f, 0.9f, 0.0f}},            // short of where the clip goes
        {1, {0.4f, -0.5f, 170 * kDegree}},  // behind
        {7, {1.0f, 2.5f, 20 * kDegree}},    // the clip turns by itself
        {5, {2.0f, 6.0f, 45 * kDegree}},    // run
        {0, {0.7f, 1.2f, 40 * kDegree}},    // no movement in the clip: added
        {4, {2.0f, 0.5f, -30 * kDegree}},   // strafe
    };
    float worst_position = 0.0f, worst_angle = 0.0f, worst_space = 0.0f;
    for (const Case& c : cases) {
        static Trace traces[3];
        for (int s = 0; s < 3; ++s) run(c, &traces[s], kSpaces[s]);
        for (int s = 0; s < 3; ++s) {
            const Frame& f = traces[s].frames[kEndFrame - 1];
            const float units =
                hypotf(f.at.right - c.target.right, f.at.forward - c.target.forward) / kSpaces[s].meters_per_unit;
            const float angle = angle_error(f.at.yaw, c.target.yaw);
            if (units > worst_position) worst_position = units;
            if (angle > worst_angle) worst_angle = angle;
            if (!(units <= 1.0e-3f && angle <= 0.5f * kDegree))
                printf("gait %u space %s: %g units, %g deg off\n", c.gait, kSpaces[s].name, double(units),
                       double(angle / kDegree));
            CHECK(units <= 1.0e-3f);
            CHECK(angle <= 0.5f * kDegree);
            CHECK(fabsf(f.up) < 1.0e-4f);
        }
        for (int i = 0; i < kFrames; ++i)
            for (int s = 0; s < 3; s += 2) {
                const Frame& a = traces[1].frames[i];
                const Frame& b = traces[s].frames[i];
                const float scale = 1.0f + fabsf(a.at.right) + fabsf(a.at.forward);
                const float d = fmaxf(hypotf(a.at.right - b.at.right, a.at.forward - b.at.forward) / scale,
                                      angle_error(a.at.yaw, b.at.yaw));
                if (d > worst_space) worst_space = d;
            }
        // Outside the window the input passes through untouched.
        const ages_transform own = clip_delta(kGaits[c.gait]);
        CHECK(memcmp(&traces[1].frames[0].delta, &own, sizeof own) == 0);
        CHECK(memcmp(&traces[1].frames[kFrames - 1].delta, &own, sizeof own) == 0);
    }
    printf("warp to target: worst %.2e units, %.3f deg; space difference %.2e\n", double(worst_position),
           double(worst_angle / kDegree), double(worst_space));
    CHECK(worst_space <= 1.0e-4f);
}

void test_options()
{
    static Trace a, b;
    // A followed target is where it is at the end; a fixed one where it was
    // when the window opened.
    Case moving = {1, {0.5f, 2.0f, 0.0f}};
    moving.drift = {0.6f, 0.2f, 0.0f};
    moving.target_flags = AGES_WARP_TARGET_FOLLOW;
    run(moving, &a);
    CHECK(hypotf(a.frames[kEndFrame - 1].at.right - (0.5f + 0.6f * kEnd),
                 a.frames[kEndFrame - 1].at.forward - (2.0f + 0.2f * kEnd)) < 1.0e-3f);
    moving.target_flags = 0;
    run(moving, &b);
    const float opened = kStart + kDt;  // the first frame inside the window
    CHECK(hypotf(b.frames[kEndFrame - 1].at.right - (0.5f + 0.6f * opened),
                 b.frames[kEndFrame - 1].at.forward - (2.0f + 0.2f * opened)) < 2.0e-2f);

    // Facing the target instead of matching its rotation.
    Case facing = {1, {2.0f, 2.0f, 150 * kDegree}};
    facing.flags = AGES_WARP_FLAG_TRANSLATION | AGES_WARP_FLAG_IGNORE_VERTICAL | AGES_WARP_FLAG_ROTATION |
                   AGES_WARP_FLAG_ROTATE_FACING;
    run(facing, &a);
    {
        const Place from = a.frames[kEndFrame - 2].at;
        const float want = dmath::atan2(2.0f - from.right, 2.0f - from.forward);
        CHECK(angle_error(a.frames[kEndFrame - 1].at.yaw, want) < 2.0f * kDegree);
    }

    // Rotation limited to a rate, clamped and constant.
    for (uint32_t kind : {AGES_WARP_FLAG_ROTATE_CLAMPED, AGES_WARP_FLAG_ROTATE_CONSTANT}) {
        for (uint32_t gait : {1u, 7u}) {
            Case limited = {gait, {0.5f, 2.0f, 120 * kDegree}};
            limited.flags = AGES_WARP_FLAG_TRANSLATION | AGES_WARP_FLAG_ROTATION | kind;
            limited.rate = 1.0f;  // rad/s
            run(limited, &a);
            const float own = fabsf(kGaits[gait].turn) * kDt;
            for (int i = 16; i < kEndFrame; ++i)
                CHECK(angle_error(a.frames[i].at.yaw, a.frames[i - 1].at.yaw) <= 1.0f * kDt + own + 1.0e-4f);
            const float turned = a.frames[kEndFrame - 1].at.yaw - a.frames[14].at.yaw;
            CHECK(turned > 0.9f);  // a full second at the limit, toward the target
        }
    }

    // Translation only, rotation only.
    Case parts = {1, {1.0f, 2.0f, 90 * kDegree}};
    parts.flags = AGES_WARP_FLAG_TRANSLATION;
    run(parts, &a);
    CHECK(fabsf(a.frames[kEndFrame - 1].at.yaw) < 1.0e-5f);
    CHECK(hypotf(a.frames[kEndFrame - 1].at.right - 1.0f, a.frames[kEndFrame - 1].at.forward - 2.0f) < 1.0e-3f);
    parts.flags = AGES_WARP_FLAG_ROTATION;
    run(parts, &a);
    CHECK(angle_error(a.frames[kEndFrame - 1].at.yaw, 90 * kDegree) < 0.5f * kDegree);

    // Scale only.
    Case scaled = {1, {0, 0, 0}};
    scaled.mode = AGES_WARP_MODE_SCALE;
    scaled.third = 2.0f;
    scaled.has_target = false;
    run(scaled, &a);
    CHECK(fabsf(a.frames[kFrames - 1].at.forward - 1.5f * (2.0f + 1.0f)) < 2.0e-2f);

    // No target, or no weight: the clip's own motion.
    Case none = {1, {1.0f, 1.0f, 1.0f}};
    none.has_target = false;
    run(none, &a);
    CHECK(fabsf(a.frames[kFrames - 1].at.forward - 3.0f) < 1.0e-4f && fabsf(a.frames[kFrames - 1].at.right) < 1.0e-5f);
    none.has_target = true;
    none.weight = 0.0f;
    run(none, &a);
    CHECK(fabsf(a.frames[kFrames - 1].at.forward - 3.0f) < 1.0e-4f && fabsf(a.frames[kFrames - 1].at.right) < 1.0e-5f);
}

void test_state_and_handles()
{
    static Trace straight, resumed;
    const Case c = {7, {1.0f, 2.5f, 20 * kDegree}};
    World a(c), b(c);
    ages_transform world = origin();
    play(a, c, &straight, 0, 25, &world);
    Bytes state{ages::Host(&a.lib.host.api)};
    const ages_writer w = state.writer();
    CHECK(a.lib.desc->state_save(a.lib.ctx, &w) == AGES_OK);
    ages_transform saved = world;
    play(a, c, &straight, 25, kFrames, &world);
    CHECK(b.lib.desc->state_load(b.lib.ctx, state.data.data(), state.data.size()) == AGES_OK);
    play(b, c, &resumed, 25, kFrames, &saved);
    CHECK(memcmp(&straight.frames[25], &resumed.frames[25], (kFrames - 25) * sizeof(Frame)) == 0);

    CHECK(a.lib.api->warper_destroy(a.lib.ctx, a.warper) == AGES_OK);
    CHECK(a.lib.api->warper_destroy(a.lib.ctx, a.warper) == AGES_ERR_INVALID_HANDLE);
    ages_warper none = {};
    ages_warper_desc d = {};
    d.size = sizeof d;
    d.version = 99;
    CHECK(a.lib.api->warper_create(a.lib.ctx, &d, &none) == AGES_ERR_VERSION);
    CHECK(a.lib.api->warper_create(a.lib.ctx, nullptr, &none) == AGES_ERR_INVALID_ARG);
}

}  // namespace

int main()
{
    test_reach();
    test_options();
    test_state_and_handles();
    printf("AGES-PASS motion warper\n");
    return 0;
}
