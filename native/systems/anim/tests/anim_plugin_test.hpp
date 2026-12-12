// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A running ages_anim context for the tests, driven through the C ABI.
#ifndef AGES_ANIM_PLUGIN_TEST_HPP
#define AGES_ANIM_PLUGIN_TEST_HPP

#include "ages/ages_anim.h"
#include "anim_test.hpp"

extern "C" const ages_plugin_desc* ages_plugin_get(uint32_t host_abi_major);

namespace anim_test {

struct Plugin {
    AnimHost host;
    const ages_plugin_desc* desc = nullptr;
    const ages_anim_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    explicit Plugin(const ages_space& space)
    {
        host.space = space;
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc);
        api = static_cast<const ages_anim_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    }
    ~Plugin()
    {
        desc->shutdown(ctx);
        CHECK(host.live == 0);
    }
    void add(ages_asset_id id, const Blob& b)
    {
        CHECK(api->asset_register(ctx, id, b.data, b.size, AGES_ASSET_REG_COPY) == AGES_OK);
    }
    void skeleton(ages_asset_id id, const ages_skeleton_desc& d, Blob* out)
    {
        const ages_writer w = out->writer();
        CHECK(api->skeleton_cook(ctx, &d, &w) == AGES_OK);
        add(id, *out);
    }
    void clip(ages_asset_id id, ages_asset_id skel, const ages_clip_desc& d, Blob* out)
    {
        const ages_writer w = out->writer();
        CHECK(api->clip_cook(ctx, skel, &d, &w) == AGES_OK);
        add(id, *out);
    }
    ages_anim_player player(ages_asset_id skel, uint32_t layers, const uint32_t* curves = nullptr,
                            uint32_t curve_count = 0)
    {
        ages_anim_player_desc d = {};
        d.size = sizeof d;
        d.version = AGES_ANIM_PLAYER_DESC_VERSION;
        d.skeleton = skel;
        d.layer_count = layers;
        d.user_data = 42;
        d.curve_name_ids = curves;
        d.curve_count = curve_count;
        ages_anim_player p = {};
        CHECK(api->player_create(ctx, &d, &p) == AGES_OK);
        return p;
    }
    void play(ages_anim_player p, ages_asset_id clip, float blend = 0.0f, uint32_t layer = 0, uint32_t flags = 0,
              float rate = 1.0f, float weight = 1.0f, uint32_t group = 0, float start = 0.0f)
    {
        const ages_anim_play_cmd c = {p, clip, layer, flags, start, rate, weight, blend, AGES_ANIM_BLEND_LINEAR, group};
        uint32_t failed = 9;
        CHECK(api->apply_commands(ctx, &c, 1, nullptr, 0, &failed) == AGES_OK && failed == 0);
    }
    void param(ages_anim_player p, int32_t what, float value, float blend = 0.0f, uint32_t layer = 0, uint32_t slot = 0)
    {
        const ages_anim_param_cmd c = {p, what, layer, slot, value, blend, 0};
        uint32_t failed = 9;
        CHECK(api->apply_commands(ctx, nullptr, 0, &c, 1, &failed) == AGES_OK && failed == 0);
    }
};

// Outputs of one evaluate_range call over `count` players of one skeleton.
struct Frame {
    uint32_t count, bones, curve_count, max_events;
    ages_transform* poses;
    ages_transform* root;
    float* curves;
    ages_anim_event* events;
    uint32_t* event_counts;
    uint32_t* pose_offsets;
    uint32_t* curve_offsets;
    const ages_anim_player* players;

    Frame(const ages_anim_player* list, uint32_t n, uint32_t bone_count, uint32_t curves_per = 0, uint32_t ev = 16)
        : count(n), bones(bone_count), curve_count(curves_per), max_events(ev), players(list)
    {
        poses = static_cast<ages_transform*>(calloc(size_t(n) * bones, sizeof *poses));
        root = static_cast<ages_transform*>(calloc(n, sizeof *root));
        curves = static_cast<float*>(calloc(size_t(n) * (curves_per ? curves_per : 1), sizeof *curves));
        events = static_cast<ages_anim_event*>(calloc(size_t(n) * ev, sizeof *events));
        event_counts = static_cast<uint32_t*>(calloc(n, sizeof *event_counts));
        pose_offsets = static_cast<uint32_t*>(calloc(n, sizeof *pose_offsets));
        curve_offsets = static_cast<uint32_t*>(calloc(n, sizeof *curve_offsets));
        for (uint32_t i = 0; i < n; ++i) pose_offsets[i] = i * bones, curve_offsets[i] = i * curves_per;
    }
    Frame(const Frame&) = delete;
    ~Frame()
    {
        free(poses), free(root), free(curves), free(events), free(event_counts), free(pose_offsets);
        free(curve_offsets);
    }
    ages_anim_frame abi(float dt, uint32_t flags = 0) const
    {
        ages_anim_frame f = {};
        f.size = sizeof f;
        f.version = AGES_ANIM_FRAME_VERSION;
        f.dt = dt;
        f.flags = flags;
        f.players = players;
        f.player_count = count;
        f.poses = poses;
        f.pose_offsets = pose_offsets;
        f.root_motion = root;
        f.curves = curves;
        f.curve_offsets = curve_offsets;
        f.events = events;
        f.event_counts = event_counts;
        f.max_events_per_player = max_events;
        return f;
    }
    void run(Plugin& p, float dt, uint32_t flags = 0)
    {
        const ages_anim_frame f = abi(dt, flags);
        p.api->evaluate_range(p.ctx, &f, 0, count, 0);
    }
};

}  // namespace anim_test

#endif
