// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// APLR: save -> load -> save is byte-identical, a loaded context continues
// bit for bit, and damaged state is refused without breaking the context.
#include "ages/core/blob.hpp"
#include "anim_plugin_test.hpp"

using namespace anim_test;

namespace {

constexpr uint32_t kBones = 20, kPlayers = 12;
constexpr ages_asset_id kSkel = 1, kWalk = 2, kRun = 3, kMask = 4;

struct Assets {
    Blob skel, walk, run, mask;
    Assets()
    {
        Plugin p(space_y_up_lh_m());
        const ProceduralSkeleton ps(kBones);
        const Space space(space_y_up_lh_m());
        p.skeleton(kSkel, ps.desc(), &skel);
        const ProceduralClip a(ps, 31, 30.0f, space), b(ps, 16, 30.0f, space, 0.8f, 200.0f, 0.5f);
        const ages_clip_event events[2] = {make_event(AGES_CLIP_EVENT_SYNC, 0.0f, 0.0f, "left"),
                                           make_event(AGES_CLIP_EVENT_WINDOW, 0.1f, 0.4f, "window")};
        ages_clip_desc d = a.desc();
        d.events = events;
        d.event_count = 2;
        p.clip(kWalk, kSkel, d, &walk);
        d = b.desc();
        d.events = events;
        d.event_count = 2;
        p.clip(kRun, kSkel, d, &run);
        float weights[kBones];
        for (uint32_t i = 0; i < kBones; ++i) weights[i] = float(i % 2);
        const ages_writer w = mask.writer();
        CHECK(p.api->mask_cook(p.ctx, kSkel, weights, kBones, &w) == AGES_OK);
    }
    void add(Plugin& p) const
    {
        p.add(kSkel, skel);
        p.add(kWalk, walk);
        p.add(kRun, run);
        p.add(kMask, mask);
    }
};

void drive(Plugin& p, const ages_anim_player* players, uint32_t step)
{
    const ages_anim_player who = players[(step * 7) % kPlayers];
    p.play(who, step % 3 ? kWalk : kRun, 0.15f, step % 2, step % 5 == 0 ? AGES_ANIM_PLAY_ADD_SLOT : 0u,
           step % 11 == 0 ? -1.0f : 1.0f, 0.7f, step % 4 == 0 ? ages_name_id("g") : 0u);
    if (step % 6 == 0) p.param(who, AGES_ANIM_PARAM_LAYER_WEIGHT, 0.4f, 0.3f, 1);
}

}  // namespace

int main()
{
    const Assets assets;
    Blob saved, again;
    ages_anim_player players[kPlayers];
    const uint32_t curves[1] = {ages_name_id("phase")};
    Plugin a(space_y_up_lh_m());
    assets.add(a);
    for (uint32_t i = 0; i < kPlayers; ++i) {
        players[i] = a.player(kSkel, 2, curves, i % 2);
        ages_anim_layer_desc layer = {sizeof layer, AGES_ANIM_LAYER_DESC_VERSION, AGES_ANIM_LAYER_OVERRIDE, 1.0f,
                                      i % 3 ? kMask : 0};
        CHECK(a.api->player_set_layer(a.ctx, players[i], 1, &layer) == AGES_OK);
    }
    CHECK(a.api->player_destroy(a.ctx, players[5]) == AGES_OK);  // a hole in the pool
    players[5] = a.player(kSkel, 2, curves, 1);
    CHECK(a.api->player_destroy(a.ctx, players[3]) == AGES_OK);
    players[3] = players[0];

    Frame fa(players, kPlayers, kBones, 1), fb(players, kPlayers, kBones, 1);
    for (uint32_t step = 0; step < 50; ++step) {
        drive(a, players, step);
        fa.run(a, 1.0f / 60.0f);
    }
    ages_writer w = saved.writer();
    CHECK(a.desc->state_save(a.ctx, &w) == AGES_OK);

    Plugin b(space_y_up_lh_m());
    assets.add(b);
    CHECK(b.desc->state_load(b.ctx, saved.data, saved.size) == AGES_OK);
    w = again.writer();
    CHECK(b.desc->state_save(b.ctx, &w) == AGES_OK);
    CHECK(again.size == saved.size && memcmp(again.data, saved.data, size_t(saved.size)) == 0);

    // Slot 3 is skipped below, so both sets of outputs must start out equal.
    memset(fa.poses, 0, sizeof(ages_transform) * kPlayers * kBones);
    memset(fa.root, 0, sizeof(ages_transform) * kPlayers);
    memset(fa.curves, 0, sizeof(float) * kPlayers);
    memset(fa.event_counts, 0, sizeof(uint32_t) * kPlayers);
    for (uint32_t step = 50; step < 120; ++step) {
        drive(a, players, step);
        drive(b, players, step);
        // players[3] aliases players[0]: evaluate the distinct ones.
        const ages_anim_frame x = fa.abi(1.0f / 60.0f), y = fb.abi(1.0f / 60.0f);
        for (uint32_t i = 0; i < kPlayers; ++i) {
            if (i == 3) continue;
            a.api->evaluate_range(a.ctx, &x, i, i + 1, 0);
            b.api->evaluate_range(b.ctx, &y, i, i + 1, 0);
        }
        CHECK(memcmp(fa.poses, fb.poses, sizeof(ages_transform) * kPlayers * kBones) == 0);
        CHECK(memcmp(fa.root, fb.root, sizeof(ages_transform) * kPlayers) == 0);
        CHECK(memcmp(fa.curves, fb.curves, sizeof(float) * kPlayers) == 0);
        CHECK(memcmp(fa.event_counts, fb.event_counts, sizeof(uint32_t) * kPlayers) == 0);
    }
    // New handles keep matching after the load.
    CHECK(a.player(kSkel, 1).id == b.player(kSkel, 1).id);

    // Damaged state: refused (or accepted if harmless), never a crash, and the
    // context stays usable.
    uint8_t* bad = static_cast<uint8_t*>(malloc(size_t(saved.size)));
    uint32_t seed = 1, refused = 0;
    for (int i = 0; i < 4000; ++i) {
        memcpy(bad, saved.data, size_t(saved.size));
        uint64_t size = saved.size;
        for (int k = 0; k <= i % 4; ++k) {
            seed = seed * 1664525u + 1013904223u;
            const uint64_t at = sizeof(ages_state_header) + seed % (saved.size - sizeof(ages_state_header) - 4);
            if (i % 3 == 0) bad[at] ^= uint8_t(1u << (seed >> 29));
            else if (i % 3 == 1) memset(bad + (at & ~uint64_t(3)), 0xFF, 4);
            else bad[at] = uint8_t(seed >> 24);
        }
        if (i % 50 == 49) size = (seed % saved.size) & ~uint64_t(7);
        if (size >= sizeof(ages_state_header)) {
            ages_state_header h;
            memcpy(&h, bad, sizeof h);
            h.total_size = size;
            h.crc32 = ages::crc32(bad + sizeof h, size - sizeof h);
            memcpy(bad, &h, sizeof h);
        }
        const ages_result r = b.desc->state_load(b.ctx, bad, size);
        int64_t live = -1;
        CHECK(b.desc->query(b.ctx, "players", &live) == AGES_OK);
        if (r < 0) {
            ++refused;
            CHECK(live == 0);
        } else {
            Frame f(players, kPlayers, kBones, 1);
            for (uint32_t n = 0; n < kPlayers; ++n) {
                const ages_anim_frame x = f.abi(0.05f);
                b.api->evaluate_range(b.ctx, &x, n, n + 1, 0);
            }
        }
    }
    free(bad);
    CHECK(refused > 1000);
    CHECK(b.desc->state_load(b.ctx, saved.data, saved.size) == AGES_OK);
    puts("anim test_state: OK");
    return 0;
}
