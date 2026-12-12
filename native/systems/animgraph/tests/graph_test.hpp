// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the animgraph tests: a library context with a skeleton and two clips,
// and a graph instance driven through the function table.
#ifndef AGES_ANIMGRAPH_GRAPH_TEST_HPP
#define AGES_ANIMGRAPH_GRAPH_TEST_HPP

#include "../../anim/tests/anim_test.hpp"
#include "ages/ages_animgraph.h"
#include "ages/ages_plugin.h"
#include "ages/animcore/asset_blob.hpp"

extern "C" const ages_plugin_desc* ages_plugin_get(uint32_t host_abi_major);

namespace graph_test {

using namespace anim_test;

constexpr uint32_t kBones = 9, kFrames = 31;
constexpr ages_asset_id kSkel = 1, kWalk = 2, kRun = 3, kSpace = 4, kMontage = 5, kGraph = 6;

struct World {
    AnimHost host;
    const ages_plugin_desc* desc = nullptr;
    const ages_animgraph_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    ProceduralSkeleton ps{kBones};
    Blob skel, walk, run, space, montage, graph;

    void add(ages_asset_id id, const Blob& b)
    {
        CHECK(api->asset_register(ctx, id, b.data, b.size, AGES_ASSET_REG_COPY) == AGES_OK);
    }
    void clip(ages_asset_id id, Blob& out, float walk_distance, float swing = 0.5f)
    {
        const Space axes{space_y_up_lh_m()};
        ProceduralClip c(ps, kFrames, 30.0f, axes, swing, walk_distance);
        SkeletonView view;
        CHECK(skeleton_open(skel.data, skel.size, &view) == AGES_OK);
        const ages_writer w = out.writer();
        CHECK(clip_encode(ages::Host(&host.api), view, c.desc(), &w) == AGES_OK);
        add(id, out);
    }
    World()
    {
        host.space = space_y_up_lh_m();
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc);
        api = static_cast<const ages_animgraph_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);

        const ages_writer sw = skel.writer();
        CHECK(skeleton_encode(ages::Host(&host.api), ps.desc(), &sw) == AGES_OK);
        add(kSkel, skel);
        clip(kWalk, walk, 1.0f);
        clip(kRun, run, 3.0f);
    }
    ~World() { desc->shutdown(ctx); }
};

inline ages_ag_node node(int32_t kind, uint32_t first_input = 0, uint32_t input_count = 0)
{
    ages_ag_node n = {};
    n.kind = kind;
    n.first_input = first_input;
    n.input_count = input_count;
    for (int32_t& p : n.params) p = -1;
    return n;
}

// One instance of a cooked and registered graph, one frame at a time.
struct Player {
    World& w;
    ages_animgraph_instance instance = {};
    ages_transform poses[kBones] = {};
    ages_transform root = {};
    uint32_t pose_offset = 0, event_count = 0;
    ages_anim_event events[16] = {};

    Player(World& world, const ages_anim_graph_desc& desc, Blob& blob) : w(world)
    {
        ages_ag_diagnostic diags[8];
        uint32_t count = 0;
        const ages_writer out = blob.writer();
        CHECK(w.api->graph_cook(w.ctx, kSkel, &desc, &out, diags, 8, &count) == AGES_OK);
        w.add(kGraph, blob);
        ages_animgraph_instance_desc id = {};
        id.size = sizeof id;
        id.version = AGES_ANIMGRAPH_INSTANCE_DESC_VERSION;
        id.graph = kGraph;
        CHECK(w.api->instance_create(w.ctx, &id, &instance) == AGES_OK);
    }
    void set(const char* name, float value)
    {
        const ages_animgraph_param_cmd cmd = {instance, ages_name_id(name), value};
        uint32_t failed = 0;
        CHECK(w.api->set_params(w.ctx, &cmd, 1, &failed) == AGES_OK && failed == 0);
    }
    void run(float dt)
    {
        ages_animgraph_frame frame = {};
        frame.size = sizeof frame;
        frame.version = AGES_ANIMGRAPH_FRAME_VERSION;
        frame.dt = dt;
        frame.instances = &instance;
        frame.instance_count = 1;
        frame.poses = poses;
        frame.pose_offsets = &pose_offset;
        frame.root_motion = &root;
        frame.events = events;
        frame.event_counts = &event_count;
        frame.max_events_per_instance = 16;
        w.api->evaluate_range(w.ctx, &frame, 0, 1, 0);
    }
    float time_of(uint32_t index)
    {
        ages_animgraph_node_state states[16];
        uint32_t n = 0;
        CHECK(w.api->instance_nodes(w.ctx, instance, states, 16, &n) == AGES_OK && index < n);
        return states[index].time;
    }
    ages_animgraph_machine_state machine()
    {
        ages_animgraph_machine_state s = {};
        uint32_t n = 0;
        CHECK(w.api->instance_machines(w.ctx, instance, &s, 1, &n) == AGES_OK && n == 1);
        return s;
    }
};

}  // namespace graph_test

#endif
