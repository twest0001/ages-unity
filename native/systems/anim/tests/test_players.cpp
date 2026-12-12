// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Players: playback, crossfades, layers, root motion, events, sync, timing.
#include <math.h>
#include <time.h>

#include "anim_plugin_test.hpp"

using namespace anim_test;

namespace {

constexpr uint32_t kBones = 65;
constexpr ages_asset_id kSkel = 1, kWalk = 2, kRun = 3, kAdd = 4, kMask = 5;

struct World {
    Plugin plugin{space_y_up_lh_m()};
    Space space{space_y_up_lh_m()};
    ProceduralSkeleton ps{kBones};
    Blob skel, walk, run, add, mask;

    World()
    {
        plugin.skeleton(kSkel, ps.desc(), &skel);
        // walk: 1 s, 1 m forward; run: 0.5 s, 2 m forward.
        ProceduralClip walk_clip(ps, 31, 30.0f, space, 0.4f, 100.0f);
        ProceduralClip run_clip(ps, 16, 30.0f, space, 0.7f, 200.0f);
        const ages_clip_event walk_events[4] = {
            make_event(AGES_CLIP_EVENT_SYNC, 0.0f, 0.0f, "left"),
            make_event(AGES_CLIP_EVENT_SYNC, 0.5f, 0.5f, "right"),
            make_event(AGES_CLIP_EVENT_WINDOW, 0.2f, 0.4f, "window"),
            make_event(AGES_CLIP_EVENT_MARKER, 0.9f, 0.9f, "step"),
        };
        const ages_clip_event run_events[2] = {
            make_event(AGES_CLIP_EVENT_SYNC, 0.1f, 0.1f, "left"),
            make_event(AGES_CLIP_EVENT_SYNC, 0.3f, 0.3f, "right"),
        };
        ages_clip_desc d = walk_clip.desc();
        d.events = walk_events;
        d.event_count = 4;
        plugin.clip(kWalk, kSkel, d, &walk);
        d = run_clip.desc();
        d.events = run_events;
        d.event_count = 2;
        plugin.clip(kRun, kSkel, d, &run);

        ProceduralClip add_clip(ps, 31, 30.0f, space);
        for (uint32_t i = 0; i < 31 * kBones; ++i)
            add_clip.data[i] = Transform(euler_bone_local(0.1f, 0.0f, 0.0f), ages_vec3{0, 0, 0}).to_ages();
        d = add_clip.desc();
        d.flags |= AGES_CLIP_ADDITIVE;
        d.root_motion_mode = AGES_ROOT_MOTION_NONE;
        d.root_motion_bone = AGES_ANIM_NO_BONE;
        plugin.clip(kAdd, kSkel, d, &add);

        float weights[kBones];
        for (uint32_t i = 0; i < kBones; ++i) weights[i] = i >= 3 ? 1.0f : 0.0f;
        const ages_writer w = mask.writer();
        CHECK(plugin.api->mask_cook(plugin.ctx, kSkel, weights, kBones, &w) == AGES_OK);
        plugin.add(kMask, mask);
    }
    void sample(ages_asset_id clip, float t, ages_transform* out, float* curves = nullptr)
    {
        const ages_anim_sample_job job = {clip, t, AGES_ANIM_SAMPLE_WRAP | AGES_ANIM_SAMPLE_NO_ROOT_MOTION, out, curves};
        plugin.api->sample_range(plugin.ctx, &job, 0, 1, 0);
    }
    float slot_weights(ages_anim_player p, uint32_t layer, uint32_t* used = nullptr)
    {
        ages_anim_slot_state s[4];
        uint32_t n = 0, live = 0;
        CHECK(plugin.api->player_get_slots(plugin.ctx, p, layer, s, 4, &n) == AGES_OK && n == 4);
        float sum = 0.0f;
        for (const ages_anim_slot_state& x : s)
            if (x.clip) sum += x.weight, ++live;
        if (used) *used = live;
        return sum;
    }
};

void check_pose(const ages_transform* a, const ages_transform* b, uint32_t bones, float eps = 1e-5f)
{
    for (uint32_t i = 0; i < bones; ++i) {
        const ages_quat q = quat_closest(b[i].rot, a[i].rot);
        CHECK_NEAR(a[i].rot.x, q.x, eps);
        CHECK_NEAR(a[i].rot.w, q.w, eps);
        CHECK_NEAR(a[i].pos.x, b[i].pos.x, eps);
        CHECK_NEAR(a[i].pos.z, b[i].pos.z, eps);
    }
}

void test_playback()
{
    World w;
    const uint32_t curve_ids[2] = {ages_name_id("speed"), ages_name_id("phase")};
    const ages_anim_player p = w.plugin.player(kSkel, 1, curve_ids, 2);
    w.plugin.play(p, kWalk);
    Frame f(&p, 1, kBones, 2);
    ages_transform expect[kBones];
    float clip_curves[2], total = 0.0f;
    for (int i = 1; i <= 90; ++i) {  // three loops at 1/30 s
        f.run(w.plugin, 1.0f / 30.0f);
        total += w.space.component(f.root[0].pos, AGES_AXIS_FORWARD);
        w.sample(kWalk, float(i) / 30.0f, expect, clip_curves);
        if (i % 30 != 0) {  // at the wrap point itself the two may pick either end
            check_pose(f.poses, expect, kBones, 1e-3f);
            CHECK_NEAR(f.curves[0], clip_curves[1], 1e-3f);  // "speed" by name
            CHECK_NEAR(f.curves[1], clip_curves[0], 1e-3f);
        }
    }
    CHECK_NEAR(total, 3.0f, 1e-3f);

    // Backward: root motion reverses.
    w.plugin.param(p, AGES_ANIM_PARAM_RATE, -1.0f);
    total = 0.0f;
    for (int i = 0; i < 45; ++i) {
        f.run(w.plugin, 1.0f / 30.0f);
        total += w.space.component(f.root[0].pos, AGES_AXIS_FORWARD);
    }
    CHECK_NEAR(total, -1.5f, 1e-3f);

    // NO_ADVANCE evaluates the same pose with no root motion.
    ages_transform before[kBones];
    f.run(w.plugin, 0.1f, AGES_ANIM_FRAME_NO_ADVANCE);
    memcpy(before, f.poses, sizeof before);
    f.run(w.plugin, 0.1f, AGES_ANIM_FRAME_NO_ADVANCE);
    check_pose(f.poses, before, kBones, 0.0f);
    CHECK(dmath::length(f.root[0].pos) == 0.0f);

    // MODEL output equals local_to_model of the LOCAL output.
    ages_transform model[kBones];
    CHECK(w.plugin.api->local_to_model(w.plugin.ctx, kSkel, before, model) == AGES_OK);
    f.run(w.plugin, 0.0f, AGES_ANIM_FRAME_NO_ADVANCE | AGES_ANIM_FRAME_OUT_MODEL);
    check_pose(f.poses, model, kBones);

    // Assets in use cannot be unregistered.
    CHECK(w.plugin.api->asset_unregister(w.plugin.ctx, kWalk) == AGES_ERR_STATE);
    CHECK(w.plugin.api->asset_unregister(w.plugin.ctx, kSkel) == AGES_ERR_STATE);
    CHECK(w.plugin.api->asset_unregister(w.plugin.ctx, kRun) == AGES_OK);
    CHECK(w.plugin.api->player_destroy(w.plugin.ctx, p) == AGES_OK);
    CHECK(w.plugin.api->player_destroy(w.plugin.ctx, p) == AGES_ERR_INVALID_HANDLE);
    CHECK(w.plugin.api->asset_unregister(w.plugin.ctx, kWalk) == AGES_OK);
}

void test_crossfade_and_layers()
{
    World w;
    const ages_anim_player p = w.plugin.player(kSkel, 3);
    Frame f(&p, 1, kBones);
    w.plugin.play(p, kWalk);
    f.run(w.plugin, 0.1f);
    w.plugin.play(p, kRun, 0.4f);
    uint32_t used = 0;
    for (int i = 0; i < 2; ++i) {
        f.run(w.plugin, 0.1f);
        CHECK_NEAR(w.slot_weights(p, 0, &used), 1.0f, 1e-5f);
        CHECK(used == 2);
    }
    w.plugin.play(p, kWalk, 0.2f);  // interrupts the fade
    for (int i = 0; i < 6; ++i) {
        f.run(w.plugin, 0.1f);
        CHECK_NEAR(w.slot_weights(p, 0, &used), 1.0f, 1e-5f);
    }
    CHECK(used == 1);  // the faded slots are gone
    for (int i = 0; i < 6; ++i) w.plugin.play(p, i % 2 ? kRun : kWalk, 10.0f);  // more plays than slots
    f.run(w.plugin, 0.1f);

    // A masked upper-body layer leaves the other bones alone.
    w.plugin.play(p, kWalk);
    f.run(w.plugin, 0.0f);
    f.run(w.plugin, 0.0f);
    ages_transform base[kBones];
    memcpy(base, f.poses, sizeof base);
    ages_anim_layer_desc layer = {sizeof layer, AGES_ANIM_LAYER_DESC_VERSION, AGES_ANIM_LAYER_OVERRIDE, 1.0f, kMask};
    CHECK(w.plugin.api->player_set_layer(w.plugin.ctx, p, 1, &layer) == AGES_OK);
    w.plugin.play(p, kRun, 0.0f, 1, 0, 1.0f, 1.0f, 0, 0.25f);
    f.run(w.plugin, 0.0f);
    check_pose(f.poses, base, 3);
    ages_transform run_pose[kBones];
    w.sample(kRun, 0.25f, run_pose);
    check_pose(f.poses + 3, run_pose + 3, kBones - 3);

    // An additive layer adds its delta on top, scaled by weight.
    layer = {sizeof layer, AGES_ANIM_LAYER_DESC_VERSION, AGES_ANIM_LAYER_ADDITIVE, 0.5f, 0};
    CHECK(w.plugin.api->player_set_layer(w.plugin.ctx, p, 2, &layer) == AGES_OK);
    memcpy(base, f.poses, sizeof base);
    w.plugin.play(p, kAdd, 0.0f, 2);
    f.run(w.plugin, 0.0f);
    const ages_quat half = quat_nlerp(quat_identity(), euler_bone_local(0.1f, 0, 0), 0.5f);
    CHECK_NEAR(quat_angle_between(f.poses[7].rot, half * base[7].rot), 0.0f, 1e-3f);

    // STOP fades the layer out and returns to the reference pose.
    for (uint32_t l = 0; l < 3; ++l) w.plugin.param(p, AGES_ANIM_PARAM_STOP, 0.0f, 0.2f, l);
    f.run(w.plugin, 0.1f);
    f.run(w.plugin, 0.15f);
    SkeletonView skel;
    CHECK(skeleton_open(w.skel.data, w.skel.size, &skel) == AGES_OK);
    check_pose(f.poses, skel.ref_local, kBones);
}

uint32_t count_phase(const Frame& f, const char* name, int32_t phase)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < f.event_counts[0] && i < f.max_events; ++i)
        n += f.events[i].name_id == ages_name_id(name) && f.events[i].phase == phase;
    return n;
}

void test_events()
{
    World w;
    const ages_anim_player p = w.plugin.player(kSkel, 1);
    Frame f(&p, 1, kBones);
    w.plugin.play(p, kWalk);
    uint32_t begins = 0, ends = 0, steps = 0, lefts = 0;
    for (int i = 0; i < 40; ++i) {  // two loops of 0.05 s steps
        f.run(w.plugin, 0.05f);
        begins += count_phase(f, "window", AGES_ANIM_EVENT_BEGIN);
        ends += count_phase(f, "window", AGES_ANIM_EVENT_END);
        steps += count_phase(f, "step", AGES_ANIM_EVENT_INSTANT);
        lefts += count_phase(f, "left", AGES_ANIM_EVENT_INSTANT);
        if (f.event_counts[0]) CHECK(f.events[0].user_data == 42 && f.events[0].clip == kWalk);
    }
    CHECK(begins == 2 && ends == 2 && steps == 2 && lefts >= 2);

    // A jump emits nothing for the skipped part.
    w.plugin.param(p, AGES_ANIM_PARAM_TIME, 0.1f);
    f.run(w.plugin, 0.01f);
    w.plugin.param(p, AGES_ANIM_PARAM_TIME, 0.95f);
    f.run(w.plugin, 0.01f);
    CHECK(f.event_counts[0] == 0);

    // Fading out inside a window ends it.
    w.plugin.param(p, AGES_ANIM_PARAM_TIME, 0.25f);
    w.plugin.param(p, AGES_ANIM_PARAM_STOP, 0.0f);
    f.run(w.plugin, 0.01f);
    CHECK(count_phase(f, "window", AGES_ANIM_EVENT_END) == 1);

    // Overflow is reported as max + 1.
    Frame small(&p, 1, kBones, 0, 2);
    w.plugin.play(p, kWalk);
    small.run(w.plugin, 0.99f);
    CHECK(small.event_counts[0] == 3);
}

void test_sync()
{
    World w;
    const ages_anim_player p = w.plugin.player(kSkel, 1);
    Frame f(&p, 1, kBones);
    const uint32_t group = ages_name_id("loco");
    w.plugin.play(p, kWalk, 0.0f, 0, 0, 1.0f, 0.9f, group);
    w.plugin.play(p, kRun, 0.0f, 0, AGES_ANIM_PLAY_ADD_SLOT, 1.0f, 0.1f, group);
    for (int i = 0; i < 100; ++i) {
        f.run(w.plugin, 0.033f);
        ages_anim_slot_state s[4];
        uint32_t n = 0;
        CHECK(w.plugin.api->player_get_slots(w.plugin.ctx, p, 0, s, 4, &n) == AGES_OK);
        const float lead = s[0].time, follow = s[1].time;
        CHECK(s[0].clip == kWalk && s[1].clip == kRun);
        // walk left..right is [0, 0.5], run left..right is [0.1, 0.3]; right..left wraps.
        float expect = lead <= 0.5f ? 0.1f + lead / 0.5f * 0.2f : 0.3f + (lead - 0.5f) / 0.5f * 0.3f;
        if (expect >= 0.5f) expect -= 0.5f;
        float diff = fabsf(follow - expect);
        if (diff > 0.25f) diff = 0.5f - diff;
        CHECK_NEAR(diff, 0.0f, 1e-3f);
    }
}

void test_timing()
{
    World w;
    constexpr uint32_t kPlayers = 1000;
    static ages_anim_player players[kPlayers];
    for (uint32_t i = 0; i < kPlayers; ++i) {
        players[i] = w.plugin.player(kSkel, 2);
        ages_anim_layer_desc layer = {sizeof layer, AGES_ANIM_LAYER_DESC_VERSION, AGES_ANIM_LAYER_OVERRIDE, 0.5f, kMask};
        CHECK(w.plugin.api->player_set_layer(w.plugin.ctx, players[i], 1, &layer) == AGES_OK);
        for (uint32_t l = 0; l < 2; ++l) {
            w.plugin.play(players[i], kWalk, 0.0f, l, 0, 1.0f, 0.5f, 0, float(i % 30) / 30.0f);
            w.plugin.play(players[i], kRun, 0.0f, l, AGES_ANIM_PLAY_ADD_SLOT, 1.0f, 0.5f);
        }
    }
    Frame f(players, kPlayers, kBones);
    f.run(w.plugin, 1.0f / 60.0f);
    const long allocs = w.plugin.host.allocs;
    timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    constexpr int kFrames = 10;
    for (int i = 0; i < kFrames; ++i) f.run(w.plugin, 1.0f / 60.0f);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    CHECK(w.plugin.host.allocs == allocs);  // evaluate_range never allocates
    const double us = (double(t1.tv_sec - t0.tv_sec) * 1e6 + double(t1.tv_nsec - t0.tv_nsec) * 1e-3) /
                      (double(kFrames) * kPlayers);
    printf("  evaluate_range, %u players x %u bones x 2 layers x 2 slots: %.2f us per player\n", kPlayers, kBones, us);
}

}  // namespace

int main()
{
    test_playback();
    test_crossfade_and_layers();
    test_events();
    test_sync();
    test_timing();
    puts("anim test_players: OK");
    return 0;
}
