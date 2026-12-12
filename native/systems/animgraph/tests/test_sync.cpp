// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A walk and a run in one sync group: the follower sits at the leader's marker
// position.
#include <math.h>

#include "graph_test.hpp"

using namespace graph_test;

namespace {

constexpr ages_asset_id kSlow = 20, kFast = 21;

void marked_clip(World& w, ages_asset_id id, Blob& out, uint32_t frames, float left, float right)
{
    const Space axes{space_y_up_lh_m()};
    ProceduralClip c(w.ps, frames, 30.0f, axes);
    const ages_clip_event events[2] = {make_event(AGES_CLIP_EVENT_SYNC, left, left, "left"),
                                       make_event(AGES_CLIP_EVENT_SYNC, right, right, "right")};
    ages_clip_desc d = c.desc();
    d.events = events;
    d.event_count = 2;
    SkeletonView view;
    CHECK(skeleton_open(w.skel.data, w.skel.size, &view) == AGES_OK);
    const ages_writer writer = out.writer();
    CHECK(clip_encode(ages::Host(&w.host.api), view, d, &writer) == AGES_OK);
    w.add(id, out);
}

void test_follower_matches_markers()
{
    World w;
    Blob slow, fast, blob;
    marked_clip(w, kSlow, slow, 31, 0.0f, 0.5f);  // 1 s
    marked_clip(w, kFast, fast, 16, 0.1f, 0.3f);  // 0.5 s

    ages_ag_node nodes[4] = {node(AGES_AG_NODE_CLIP), node(AGES_AG_NODE_CLIP), node(AGES_AG_NODE_BLEND, 0, 2),
                             node(AGES_AG_NODE_OUTPUT, 2, 1)};
    nodes[0].asset = kSlow;
    nodes[1].asset = kFast;
    for (int i = 0; i < 2; ++i) {
        nodes[i].flags = AGES_AG_FLAG_LOOP;
        nodes[i].name_id = ages_name_id("gait");
    }
    nodes[2].values[0] = 0.9f;  // the fast clip is heavier, so it leads
    const int32_t inputs[3] = {0, 1, 2};
    ages_anim_graph_desc desc = {};
    desc.size = sizeof desc;
    desc.version = AGES_ANIM_GRAPH_DESC_VERSION;
    desc.node_count = 4;
    desc.input_count = 3;
    desc.nodes = nodes;
    desc.inputs = inputs;
    Player p(w, desc, blob);

    for (int i = 0; i < 40; ++i) {
        p.run(1.0f / 60.0f);
        const float leader = p.time_of(1), follower = p.time_of(0);
        float expect;
        if (leader >= 0.1f && leader < 0.3f) {
            expect = (leader - 0.1f) / 0.2f * 0.5f;  // left -> right
        } else {
            const float t = leader < 0.3f ? leader + 0.5f : leader;
            expect = 0.5f + (t - 0.3f) / 0.3f * 0.5f;  // right -> left, over the loop
        }
        float error = fabsf(follower - fmodf(expect, 1.0f));
        if (error > 0.5f) error = 1.0f - error;  // the loop point
        CHECK(error < 1e-3f);
    }
}

}  // namespace

int main()
{
    test_follower_matches_markers();
    printf("ok\n");
    return 0;
}
