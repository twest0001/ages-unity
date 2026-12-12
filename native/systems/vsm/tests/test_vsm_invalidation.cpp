// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Invalidation lists: counts and payloads for added, moved and removed casters,
// what goes in the PRE and POST phases, static promotion and radius culling.
#include <algorithm>

#include "tests/vsm_test.hpp"

using namespace test;

namespace {

typedef std::vector<ages_vsm_invalidation_item> Items;

constexpr uint32_t kThreshold = 5;
constexpr uint32_t kSunMaps = 4;

struct Scene {
    Vsm vsm;
    ages_vsm_view view;
    ages_vsm_light sun, spot;
    FrameOut last;

    explicit Scene(uint32_t extra_flags = 0, uint32_t clear_flags = 0)
    {
        ages_vsm_config c = vsm.config();
        c.clipmap_first_level = 0;
        c.clipmap_last_level = kSunMaps - 1;
        c.clipmap_first_coarse_level = -1;
        c.frames_static_threshold = kThreshold;
        c.flags = (c.flags | extra_flags) & ~clear_flags;
        vsm.configure(c);
        view = vsm.view(camera(0, 0, 2));
        sun = vsm.light(directional(0.1f, 0, -1));
        spot = vsm.light(spot_light(3, 0, 4, 12));
        run(3);
    }
    FrameOut& run(int frames = 1)
    {
        for (int i = 0; i < frames; ++i) last = vsm.frame({{view, sun}, {view, spot}});
        return last;
    }
    // Ids of last frame's maps: the sun's levels and, if asked, the spot.
    std::vector<int32_t> ids(bool with_spot = true) const
    {
        std::vector<int32_t> out;
        for (uint32_t m = 0; m < kSunMaps; ++m) out.push_back(last.bindings[0].vsm_id + m);
        if (with_spot) out.push_back(last.bindings[1].vsm_id);
        return out;
    }
    ages_vsm_caster_desc update(ages_vsm_caster h, ages_vsm_caster_desc d)
    {
        CHECK_OK(vsm.api->caster_update(vsm.ctx, &h, &d, 1));
        return d;
    }
    void notify(ages_vsm_caster h, int32_t type)
    {
        const ages_vsm_caster_event e = {h, type, 0};
        CHECK_OK(vsm.api->caster_notify(vsm.ctx, &e, 1));
    }
    bool dynamic(ages_vsm_caster h) const
    {
        const uint32_t slot = uint32_t(h.id) - 1;
        return slot / 32 < last.dynamic.size() && (last.dynamic[slot / 32] >> (slot % 32)) & 1;
    }
};

// The items of one caster against a list of maps.
void add(Items* out, uint32_t first, uint32_t count, const std::vector<int32_t>& ids, uint32_t flags = 0)
{
    for (int32_t id : ids)
        for (uint32_t done = 0; done < count; done += 64)
            out->push_back({first + done, std::min(count - done, 64u), (uint32_t(id) << 8) | flags, 0});
}

bool same(const Items& a, const Items& b)
{
    return a.size() == b.size() && (a.empty() || memcmp(a.data(), b.data(), a.size() * sizeof a[0]) == 0);
}

void add_move_remove()
{
    Scene s;
    CHECK(s.last.pre.empty() && s.last.post.empty());
    const ages_vsm_caster_desc a_desc = caster(2, 0, 1, 0, 130);
    const ages_vsm_caster a = s.vsm.cast(a_desc);
    const ages_vsm_caster b = s.vsm.cast(caster(1, 1, 1, 200, 10));
    const ages_vsm_caster far_one = s.vsm.cast(caster(500, 0, 1, 300, 64));

    std::vector<int32_t> ids = s.ids(), sun_only = s.ids(false);
    s.run();
    Items post;
    add(&post, 0, 130, ids);
    add(&post, 200, 10, ids);
    add(&post, 300, 64, sun_only);  // beyond the spot's radius
    CHECK(s.last.pre.empty() && same(s.last.post, post));
    CHECK(!s.dynamic(a) && !s.dynamic(b));

    s.run();
    CHECK(s.last.pre.empty() && s.last.post.empty());

    // Moved to a new instance range: old range before the upload, new after.
    ids = s.ids();
    ages_vsm_caster_desc moved = a_desc;
    moved.first_instance = 1000;
    moved.instance_count = 30;
    moved.bounds_center[0] = 2.5;
    s.update(a, moved);
    s.run();
    Items pre;
    add(&pre, 0, 130, ids);
    post.clear();
    add(&post, 1000, 30, ids);
    CHECK(same(s.last.pre, pre) && same(s.last.post, post));
    CHECK(s.dynamic(a) && !s.dynamic(b));

    // Moved out of the spot light's reach: only PRE still touches the spot.
    ids = s.ids();
    sun_only = s.ids(false);
    ages_vsm_caster_desc away = moved;
    away.bounds_center[0] = 400;
    s.update(a, away);
    s.run();
    pre.clear();
    add(&pre, 1000, 30, ids);
    post.clear();
    add(&post, 1000, 30, sun_only);
    CHECK(same(s.last.pre, pre) && same(s.last.post, post));

    // Removed: old range, PRE only; the handle is dead at once.
    ids = s.ids();
    CHECK_OK(s.vsm.api->caster_destroy(s.vsm.ctx, &b, 1));
    CHECK(s.vsm.api->caster_destroy(s.vsm.ctx, &b, 1) == AGES_ERR_INVALID_HANDLE);
    ages_vsm_caster_desc d = caster(1, 1, 1, 200, 10);
    CHECK(s.vsm.api->caster_update(s.vsm.ctx, &b, &d, 1) == AGES_ERR_INVALID_HANDLE);
    CHECK(s.vsm.stats().caster_count == 2);
    s.run();
    pre.clear();
    add(&pre, 200, 10, ids);
    CHECK(same(s.last.pre, pre) && s.last.post.empty());

    // Created and destroyed between frames: the GPU never saw it.
    const ages_vsm_caster brief = s.vsm.cast(caster(1, 0, 1, 700, 5));
    CHECK_OK(s.vsm.api->caster_destroy(s.vsm.ctx, &brief, 1));
    // A handle listed twice is refused as a whole.
    const ages_vsm_caster twice[2] = {far_one, far_one};
    CHECK(s.vsm.api->caster_destroy(s.vsm.ctx, twice, 2) == AGES_ERR_INVALID_HANDLE);
    CHECK(s.vsm.stats().caster_count == 2);
    s.run();
    CHECK(s.last.pre.empty() && s.last.post.empty());
}

void modes_and_events()
{
    Scene s;
    const ages_vsm_caster always = s.vsm.cast(caster(1, 0, 1, 0, 1, 0, AGES_VSM_INVALIDATE_ALWAYS));
    const ages_vsm_caster rigid = s.vsm.cast(caster(1, 0, 1, 1, 1, 0, AGES_VSM_INVALIDATE_RIGID));
    const ages_vsm_caster fixed = s.vsm.cast(caster(1, 0, 1, 2, 1, 0, AGES_VSM_INVALIDATE_STATIC));
    const ages_vsm_caster skinned = s.vsm.cast(caster(1, 0, 1, 3, 1, AGES_VSM_CASTER_DEFORMABLE));
    const ages_vsm_caster plain = s.vsm.cast(caster(1, 0, 1, 4, 1));
    const ages_vsm_caster hidden = s.vsm.cast(caster(1, 0, 1, 5, 1, AGES_VSM_CASTER_HIDDEN));
    s.run(2);

    // Every frame: the ALWAYS caster and the deformable one, before the upload.
    std::vector<int32_t> ids = s.ids();
    s.run();
    Items pre;
    add(&pre, 0, 1, ids);
    add(&pre, 3, 1, ids);
    CHECK(same(s.last.pre, pre) && s.last.post.empty());
    CHECK(s.dynamic(always) && s.dynamic(skinned) && !s.dynamic(plain));

    // RIGID and STATIC ignore deformation; STATIC ignores movement too.
    s.notify(rigid, AGES_VSM_EVENT_DEFORMED);
    s.notify(fixed, AGES_VSM_EVENT_DEFORMED);
    s.notify(fixed, AGES_VSM_EVENT_MOVED);
    ids = s.ids();
    s.run();
    pre.clear();
    add(&pre, 0, 1, ids);
    add(&pre, 3, 1, ids);
    CHECK(same(s.last.pre, pre) && s.last.post.empty());
    CHECK(!s.dynamic(rigid) && !s.dynamic(fixed));

    // AUTO deformation and any RIGID movement: PRE and POST.
    s.notify(plain, AGES_VSM_EVENT_DEFORMED);
    s.notify(rigid, AGES_VSM_EVENT_MOVED);
    s.notify(hidden, AGES_VSM_EVENT_MOVED);  // hidden casters still cast
    ids = s.ids();
    s.run();
    pre.clear();
    add(&pre, 0, 1, ids);
    add(&pre, 1, 1, ids);
    add(&pre, 3, 1, ids);
    add(&pre, 4, 1, ids);
    add(&pre, 5, 1, ids);
    Items post;
    add(&post, 1, 1, ids);
    add(&post, 4, 1, ids);
    add(&post, 5, 1, ids);
    CHECK(same(s.last.pre, pre) && same(s.last.post, post));
    CHECK(s.dynamic(plain) && s.dynamic(rigid) && s.dynamic(hidden));

    // Revealed: invalidate once, stay static.
    const ages_vsm_caster quiet = s.vsm.cast(caster(1, 0, 1, 6, 1));
    s.run(2);
    s.notify(quiet, AGES_VSM_EVENT_REVEALED);
    ids = s.ids();
    s.run();
    pre.clear();
    add(&pre, 0, 1, ids);
    add(&pre, 3, 1, ids);
    add(&pre, 6, 1, ids);
    CHECK(same(s.last.pre, pre) && !s.dynamic(quiet));

    // Turning shadows off removes the pages, turning them on adds them.
    ages_vsm_caster_desc d = caster(1, 0, 1, 6, 1);
    d.flags &= ~AGES_VSM_CASTER_CAST_SHADOW;
    s.update(quiet, d);
    ids = s.ids();
    s.run();
    CHECK(same(s.last.pre, pre) && s.last.post.empty());
    pre.resize(pre.size() - ids.size());
    s.run();
    CHECK(s.last.pre.size() == pre.size() && s.last.post.empty());
    d.flags |= AGES_VSM_CASTER_CAST_SHADOW;
    s.update(quiet, d);
    ids = s.ids();
    s.run();
    post.clear();
    add(&post, 6, 1, ids);
    // The casters last moved six frames ago turn static now, after the events.
    add(&post, 1, 1, ids, AGES_VSM_INVALIDATION_FORCE_STATIC);
    add(&post, 4, 1, ids, AGES_VSM_INVALIDATION_FORCE_STATIC);
    add(&post, 5, 1, ids, AGES_VSM_INVALIDATION_FORCE_STATIC);
    CHECK(same(s.last.post, post) && s.last.pre.size() == pre.size());
}

void static_promotion()
{
    Scene s;
    const ages_vsm_caster mover = s.vsm.cast(caster(1, 0, 1, 40, 70));
    const ages_vsm_caster eager = s.vsm.cast(caster(1, 0, 1, 200, 3, AGES_VSM_CASTER_OFTEN_MOVING));
    CHECK(s.vsm.stats().dynamic_caster_count == 1);
    s.run(2);
    CHECK(!s.dynamic(mover) && s.dynamic(eager));
    s.notify(mover, AGES_VSM_EVENT_MOVED);
    s.run();  // the last invalidation of `mover`
    CHECK(s.dynamic(mover));

    // `eager` turns static first, two frames earlier than `mover`.
    int eager_frame = -1, mover_frame = -1;
    for (int quiet = 1; quiet <= 10; ++quiet) {
        const std::vector<int32_t> ids = s.ids();
        s.run();
        Items post;
        if (quiet == int(kThreshold) - 1) add(&post, 200, 3, ids, AGES_VSM_INVALIDATION_FORCE_STATIC);
        if (quiet == int(kThreshold) + 1) add(&post, 40, 70, ids, AGES_VSM_INVALIDATION_FORCE_STATIC);
        CHECK(s.last.pre.empty());
        CHECK(same(s.last.post, post));
        if (eager_frame < 0 && !s.dynamic(eager)) eager_frame = quiet;
        if (mover_frame < 0 && !s.dynamic(mover)) mover_frame = quiet;
    }
    // Static after more than the threshold of frames without invalidation.
    CHECK(eager_frame == int(kThreshold) - 1);
    CHECK(mover_frame == int(kThreshold) + 1);
}

void culling_and_masks()
{
    // Without radius culling the far caster reaches the spot as well.
    Scene all(0, AGES_VSM_CFG_INVALIDATE_RADIUS_CULL);
    all.vsm.cast(caster(500, 0, 1, 0, 1));
    const std::vector<int32_t> ids = all.ids();
    all.run();
    Items post;
    add(&post, 0, 1, ids);
    CHECK(same(all.last.post, post));

    // With a receiver mask, dynamic casters' sun pages are never cached.
    Scene mask(AGES_VSM_CFG_RECEIVER_MASK_DIRECTIONAL);
    mask.vsm.cast(caster(1, 0, 1, 0, 1, AGES_VSM_CASTER_OFTEN_MOVING));
    const std::vector<int32_t> before = mask.ids();
    mask.run();
    post.clear();
    add(&post, 0, 1, {before.back()});  // the spot only
    CHECK(same(mask.last.post, post));
}

void phase_protocol()
{
    Scene s;
    const ages_vsm_caster a = s.vsm.cast(caster(1, 0, 1, 0, 100));
    const std::vector<int32_t> ids = s.ids();
    const ages_vsm_view_light pairs[2] = {{s.view, s.sun}, {s.view, s.spot}};
    ages_vsm_frame_desc f = {sizeof f, AGES_VSM_FRAME_DESC_VERSION, ++s.vsm.frame_number, 0, pairs, 2, 0};
    ages_vsm_frame_info info;
    CHECK_OK(s.vsm.api->begin_frame(s.vsm.ctx, &f, &info));
    ages_vsm_invalidation_info inv;
    CHECK(s.vsm.api->invalidation_begin(s.vsm.ctx, AGES_VSM_PHASE_POST, &inv) == AGES_ERR_STATE);
    CHECK(s.vsm.api->setup_lights_range(s.vsm.ctx, 0, 2, 0) == AGES_ERR_STATE);
    CHECK(s.vsm.api->commit_setup(s.vsm.ctx, &info) == AGES_ERR_STATE);
    CHECK_OK(s.vsm.api->invalidation_begin(s.vsm.ctx, AGES_VSM_PHASE_PRE, &inv));
    CHECK(inv.event_count == 0);
    uint32_t n = 99;
    const ages_view none = {nullptr, 0, sizeof(ages_vsm_invalidation_item), 0};
    CHECK_OK(s.vsm.api->invalidation_end(s.vsm.ctx, AGES_VSM_PHASE_PRE, none, &n));
    CHECK(n == 0);
    CHECK_OK(s.vsm.api->invalidation_begin(s.vsm.ctx, AGES_VSM_PHASE_POST, &inv));
    CHECK(inv.event_count == 1 && inv.max_items_per_event == 2 * (kSunMaps + 1));
    // Too small a buffer changes nothing and reports the size.
    CHECK(s.vsm.api->invalidation_range(s.vsm.ctx, AGES_VSM_PHASE_POST, 0, 1, 0, &none, &n) ==
          AGES_ERR_BUFFER_TOO_SMALL);
    CHECK(n == 2 * (kSunMaps + 1));
    CHECK(s.vsm.api->invalidation_range(s.vsm.ctx, AGES_VSM_PHASE_POST, 0, 1, 0, nullptr, &n) ==
          AGES_ERR_INVALID_ARG);
    CHECK(s.vsm.api->invalidation_end(s.vsm.ctx, AGES_VSM_PHASE_POST, none, &n) == AGES_ERR_BUFFER_TOO_SMALL);
    CHECK(n == 2 * (kSunMaps + 1));
    // invalidation_end alone produces the whole list.
    Items out(n), expected;
    const ages_view v = {out.data(), out.size(), sizeof out[0], 0};
    CHECK_OK(s.vsm.api->invalidation_end(s.vsm.ctx, AGES_VSM_PHASE_POST, v, &n));
    add(&expected, 0, 100, ids);
    CHECK(same(out, expected));
    CHECK(s.vsm.api->invalidation_range(s.vsm.ctx, AGES_VSM_PHASE_POST, 0, 1, 0, &v, &n) == AGES_ERR_STATE);
    CHECK_OK(s.vsm.api->commit_setup(s.vsm.ctx, &info));
    CHECK(s.vsm.api->commit_setup(s.vsm.ctx, &info) == AGES_ERR_STATE);
    CHECK_OK(s.vsm.api->end_frame(s.vsm.ctx));
    CHECK(s.vsm.api->end_frame(s.vsm.ctx) == AGES_ERR_STATE);
    (void)a;
}

}  // namespace

int main()
{
    section("added, moved and removed casters: PRE and POST items", add_move_remove);
    section("invalidation modes, events and shadow toggling", modes_and_events);
    section("static promotion after frames_static_threshold", static_promotion);
    section("radius culling and receiver-mask skip", culling_and_masks);
    section("phase order and buffer sizes", phase_protocol);
    return finish();
}
