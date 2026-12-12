// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Clip cooking: raw round trip, ACL error bound and size, root motion, events.
#include <math.h>
#include <stddef.h>

#include <initializer_list>

#include "ages/animcore/registry.hpp"
#include "anim_test.hpp"

using namespace anim_test;

namespace {

struct Fixture {
    AnimHost host;
    ages_space as = space_y_up_lh_m();
    Blob skel_blob;
    SkeletonView skel;
    Fixture(uint32_t bones, const ProceduralSkeleton& ps)
    {
        host.space = as;
        const ages_writer w = skel_blob.writer();
        CHECK(skeleton_encode(ages::Host(&host.api), ps.desc(), &w) == AGES_OK);
        CHECK(skeleton_open(skel_blob.data, skel_blob.size, &skel) == AGES_OK);
        CHECK(skel.bone_count == bones);
    }
    ClipView cook(const ages_clip_desc& desc, Blob* blob)
    {
        const ages_writer w = blob->writer();
        CHECK(clip_encode(ages::Host(&host.api), skel, desc, &w) == AGES_OK);
        ClipView view;
        CHECK(clip_open(blob->data, blob->size, &view) == AGES_OK);
        return view;
    }
};

// Largest distance between virtual vertices at `shell` on each bone, MODEL space.
float object_error(const SkeletonView& skel, const ages_transform* a_local, const ages_transform* b_local, float shell)
{
    ages_transform a[256], b[256];
    local_to_model(skel.parents, skel.bone_count, a_local, a);
    local_to_model(skel.parents, skel.bone_count, b_local, b);
    float worst = 0.0f;
    const ages_vec3 points[3] = {{shell, 0, 0}, {0, shell, 0}, {0, 0, shell}};
    for (uint32_t i = 0; i < skel.bone_count; ++i)
        for (const ages_vec3& p : points)
            worst = maxf(worst, dmath::distance(Transform::from(a[i]).transform_position(p),
                                                Transform::from(b[i]).transform_position(p)));
    return worst;
}

void test_codecs()
{
    const ProceduralSkeleton ps(60);
    Fixture fx(60, ps);
    const Space space(fx.as);
    const ProceduralClip walk(ps, 301, 30.0f, space);
    ages_clip_desc desc = walk.desc();
    desc.root_motion_mode = AGES_ROOT_MOTION_NONE;
    desc.root_motion_bone = AGES_ANIM_NO_BONE;

    desc.compression = AGES_CLIP_COMPRESS_RAW;
    Blob raw_blob;
    const ClipView raw = fx.cook(desc, &raw_blob);
    CHECK_NEAR(raw.duration, 10.0f, 1e-5f);
    ages_transform pose[60];
    float curves[2];
    for (uint32_t f = 0; f < 301; f += 7) {
        raw.sample(float(f) / 30.0f, false, pose, curves);
        for (uint32_t b = 0; b < 60; ++b) {
            CHECK_NEAR(pose[b].rot.x, walk.data[f * 60 + b].rot.x, 1e-5f);
            CHECK_NEAR(pose[b].pos.z, walk.data[f * 60 + b].pos.z, 1e-5f);
        }
        CHECK_NEAR(curves[0], walk.curves[f * 2], 1e-5f);
    }

    for (const int32_t codec : {AGES_CLIP_COMPRESS_ACL, AGES_CLIP_COMPRESS_ACL_SAFE}) {
        const float max_error = space.cm(0.02f), shell = space.cm(3.0f);
        desc.compression = codec;
        desc.max_error = max_error;
        desc.shell_distance = shell;
        Blob blob;
        const ClipView acl = fx.cook(desc, &blob);
        float worst = 0.0f;
        ages_transform exact[60];
        for (uint32_t f = 0; f < 301; ++f) {
            acl.sample(float(f) / 30.0f, false, pose, nullptr);
            raw.sample(float(f) / 30.0f, false, exact, nullptr);
            worst = maxf(worst, object_error(fx.skel, pose, exact, shell));
        }
        const float ratio = float(301u * 60u * 40u) / float(acl.compressed_bytes);
        printf("  codec %d: measured %g, reported %g, budget %g, %.1fx smaller than raw floats\n", codec,
               double(worst), double(acl.measured_max_error), double(max_error), double(ratio));
        CHECK(acl.measured_max_error <= max_error);
        CHECK(worst <= max_error * 1.05f);
        CHECK(ratio >= 4.0f);
        // Between frames the pose stays close to the raw interpolation.
        acl.sample(1.0f / 60.0f, false, pose, nullptr);
        raw.sample(1.0f / 60.0f, false, exact, nullptr);
        CHECK(object_error(fx.skel, pose, exact, shell) < max_error * 4.0f);
    }

    // One frame, two frames, scaled bones.
    for (const uint32_t frames : {1u, 2u, 17u}) {
        ProceduralClip tiny(ps, frames, 30.0f, space);
        for (uint32_t i = 0; i < frames * 60; ++i) tiny.data[i].scale = {1.0f + 0.01f * float(i % 7), 1.0f, 1.0f};
        ages_clip_desc d = tiny.desc();
        Blob blob;
        const ClipView c = fx.cook(d, &blob);
        c.sample(0.0f, true, pose, curves);
        CHECK_NEAR(pose[3].scale.x, tiny.data[3].scale.x, 1e-3f);
    }
}

// Noisy, wide-ranging tracks under a tiny budget make ACL store raw floats; the
// validator must still accept the stream.
void test_raw_bit_rate()
{
    const ProceduralSkeleton ps(6);
    Fixture fx(6, ps);
    ProceduralClip noise(ps, 40, 30.0f, Space(fx.as));
    uint32_t seed = 7;
    const auto next = [&] {
        seed = seed * 1664525u + 1013904223u;
        return float(seed >> 8) / float(1 << 24) - 0.5f;
    };
    for (uint32_t i = 0; i < 40 * 6; ++i) {
        noise.data[i].rot = quat_normalize(ages_quat{next(), next(), next(), next() + 0.7f});
        noise.data[i].pos = {500.0f * next(), 500.0f * next(), 500.0f * next()};
    }
    ages_clip_desc d = noise.desc();
    d.root_motion_mode = AGES_ROOT_MOTION_NONE;
    d.max_error = 1e-7f;
    Blob blob;
    const ClipView c = fx.cook(d, &blob);
    ages_transform pose[6];
    c.sample(0.5f, false, pose, nullptr);
    CHECK_NEAR(pose[2].pos.x, noise.data[15 * 6 + 2].pos.x, 0.01f);
}

void test_root_motion()
{
    const ProceduralSkeleton ps(8);
    Fixture fx(8, ps);
    for (const ages_space& as : {space_z_up_lh_cm(), space_y_up_lh_m(), space_y_up_rh_m()}) {
        fx.host.space = as;
        const Space space(as);
        ProceduralClip walk(ps, 31, 30.0f, space, 0.3f, 100.0f, 0.6f);
        // Start away from the origin, along the ground and up.
        for (uint32_t f = 0; f < 31; ++f) {
            ages_transform& root = walk.data[f * 8];
            root.pos = dmath::add(root.pos, space.right() * space.cm(50.0f) + space.up() * space.cm(90.0f));
        }
        ages_clip_desc desc = walk.desc();
        desc.compression = AGES_CLIP_COMPRESS_RAW;
        Blob blob;
        const ClipView c = fx.cook(desc, &blob);
        ages_transform pose[8];
        c.sample(0.5f, false, pose, nullptr);
        // The pose root stays where frame 0 was, without the ground offset.
        CHECK_NEAR(space.vertical(pose[0].pos), space.cm(90.0f), space.cm(0.01f));
        CHECK_NEAR(dmath::length(space.horizontal(pose[0].pos)), 0.0f, space.cm(0.01f));

        const Transform total = c.root_motion(0.0f, c.duration, 0);
        CHECK_NEAR(space.component(total.t, AGES_AXIS_FORWARD), space.cm(100.0f), space.cm(0.01f));
        CHECK_NEAR(space.heading(total.q * space.forward()), 0.6f, 1e-4f);
        // Many small steps (with wraps) add up to one big one.
        Transform steps, whole = c.root_motion(0.0f, 0.25f, 3);
        float t = 0.0f;
        for (int i = 0; i < 65; ++i) {
            float next = t + 0.05f;
            int loops = 0;
            if (next > c.duration + 1e-5f) next -= c.duration, loops = 1;
            steps = c.root_motion(t, next, loops) * steps;
            t = next;
        }
        CHECK_NEAR(t, 0.25f, 1e-3f);
        CHECK_NEAR(dmath::distance(steps.t, whole.t), 0.0f, space.cm(0.2f));
        // Backward is the inverse.
        const Transform back = c.root_motion(0.25f, 0.0f, -3);
        const Transform none = back * whole;
        CHECK_NEAR(dmath::length(none.t), 0.0f, space.cm(0.05f));
        CHECK_NEAR(quat_angle_between(none.q, quat_identity()), 0.0f, 1e-3f);
    }
}

void test_events()
{
    const ProceduralSkeleton ps(4);
    Fixture fx(4, ps);
    ProceduralClip walk(ps, 31, 30.0f, Space(fx.as));
    const ages_clip_event events[4] = {
        make_event(AGES_CLIP_EVENT_SYNC, 0.5f, 0.5f, "right"),
        make_event(AGES_CLIP_EVENT_SYNC, 0.0f, 0.0f, "left"),
        make_event(AGES_CLIP_EVENT_WINDOW, 0.2f, 0.4f, "window"),
        make_event(AGES_CLIP_EVENT_MARKER, 1.0f, 1.0f, "end"),
    };
    ages_clip_desc desc = walk.desc();
    desc.events = events;
    desc.event_count = 4;
    Blob blob;
    const ClipView c = fx.cook(desc, &blob);
    CHECK(c.event_count == 4 && c.sync_count == 2);
    CHECK(c.events[0].name_id == ages_name_id("left") && c.sync_markers[1].time == 0.5f);

    ClipEventHit hits[16];
    const auto name = [&](uint32_t i) { return c.events[hits[i].event].name_id; };
    CHECK(c.events_between(0.0f, 0.3f, 0, false, hits, 16) == 1);
    CHECK(name(0) == ages_name_id("window") && hits[0].phase == AGES_ANIM_EVENT_BEGIN);
    CHECK(c.events_between(0.0f, 0.3f, 0, true, hits, 16) == 2);
    CHECK(name(0) == ages_name_id("left") && hits[0].phase == AGES_ANIM_EVENT_INSTANT);
    CHECK(c.events_between(0.3f, 0.3f, 0, false, hits, 16) == 0);
    // Wrap forward: window end, right, end, left.
    CHECK(c.events_between(0.3f, 0.1f, 1, false, hits, 16) == 4);
    CHECK(hits[0].phase == AGES_ANIM_EVENT_END && name(1) == ages_name_id("right"));
    CHECK(name(2) == ages_name_id("end") && name(3) == ages_name_id("left"));
    // Backward: entering the window from its end is a begin.
    CHECK(c.events_between(0.45f, 0.1f, 0, false, hits, 16) == 2);
    CHECK(hits[0].phase == AGES_ANIM_EVENT_BEGIN && hits[0].time == 0.4f);
    CHECK(hits[1].phase == AGES_ANIM_EVENT_END && hits[1].time == 0.2f);
    CHECK(c.events_between(0.1f, 0.9f, -1, false, hits, 16) == 2);  // left, end
    CHECK(name(0) == ages_name_id("left") && name(1) == ages_name_id("end"));
    CHECK(c.events_between(0.0f, 1.0f, 0, true, hits, 2) == 5);  // total beyond capacity
}

// Curves named by id, and callers built before that field was appended.
void test_curve_ids()
{
    const ProceduralSkeleton ps(4);
    Fixture fx(4, ps);
    const ProceduralClip walk(ps, 31, 30.0f, Space(fx.as));
    ages_clip_desc named = walk.desc();
    named.compression = AGES_CLIP_COMPRESS_RAW;
    Blob by_name;
    fx.cook(named, &by_name);
    uint32_t ids[2] = {ages_name_id(named.curve_names[0]), ages_name_id(named.curve_names[1])};
    ages_clip_desc numbered = named;
    numbered.curve_names = nullptr;
    numbered.curve_name_ids = ids;
    Blob by_id;
    const ClipView view = fx.cook(numbered, &by_id);
    CHECK(view.curve_count == 2 && view.curve_name_ids[0] == ids[0] && view.curve_name_ids[1] == ids[1]);
    CHECK(by_id.size == by_name.size && memcmp(by_id.data, by_name.data, by_name.size) == 0);

    const auto cook = [&](const ages_clip_desc& d) {
        Blob blob;
        const ages_writer w = blob.writer();
        return clip_encode(ages::Host(&fx.host.api), fx.skel, d, &w);
    };
    ages_clip_desc bad = numbered;
    bad.curve_names = named.curve_names;  // both
    CHECK(cook(bad) == AGES_ERR_INVALID_ARG);
    bad.curve_names = nullptr;
    bad.curve_name_ids = nullptr;  // neither
    CHECK(cook(bad) == AGES_ERR_INVALID_ARG);
    const uint32_t twice[2] = {ids[0], ids[0]};
    bad.curve_name_ids = twice;
    CHECK(cook(bad) == AGES_ERR_INVALID_ARG);

    // A 1.0 caller's struct, allocated at exactly its size so that reading past it
    // trips the sanitizer.
    const size_t old_size = offsetof(ages_clip_desc, curve_name_ids);
    void* old = malloc(old_size);
    CHECK(old);
    named.size = uint32_t(old_size);
    memcpy(old, &named, old_size);
    Blob from_old;
    const ages_writer w = from_old.writer();
    CHECK(clip_encode(ages::Host(&fx.host.api), fx.skel, *static_cast<const ages_clip_desc*>(old), &w) == AGES_OK);
    CHECK(from_old.size == by_name.size && memcmp(from_old.data, by_name.data, by_name.size) == 0);
    free(old);
    numbered.size = uint32_t(old_size);  // too small to hold the ids
    CHECK(cook(numbered) == AGES_ERR_INVALID_ARG);
}

}  // namespace

int main()
{
    test_curve_ids();
    test_codecs();
    test_raw_bit_rate();
    test_root_motion();
    test_events();
    puts("anim test_clip: OK");
    return 0;
}
