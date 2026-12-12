// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Through the function table: blend space weights, a graph playing it into a
// slot, a montage with its events, and a state round trip.
#include "graph_test.hpp"

using namespace graph_test;

namespace {

void test_blend_space_and_montage()
{
    World w;
    const ages_blend_sample samples[2] = {{kWalk, 0.0f, 0.0f, 1.0f, 0}, {kRun, 1.0f, 0.0f, 1.0f, 0}};
    ages_blend_space_desc bs = {};
    bs.size = sizeof bs;
    bs.version = AGES_BLEND_SPACE_DESC_VERSION;
    bs.dimensions = 1;
    bs.axis_x.max_value = 1.0f;
    bs.sample_count = 2;
    bs.samples = samples;
    const ages_writer bsw = w.space.writer();
    CHECK(w.api->blend_space_cook(w.ctx, kSkel, &bs, &bsw) == AGES_OK);
    w.add(kSpace, w.space);

    ages_blend_weight weights[4];
    uint32_t n = 0;
    CHECK(w.api->blend_space_weights(w.ctx, kSpace, 0.25f, 0.0f, weights, 4, &n) == AGES_OK);
    CHECK(n == 2);
    CHECK(weights[0].sample == 0 && weights[1].sample == 1);
    CHECK_NEAR(weights[0].weight, 0.75f, 1e-5f);

    // A used clip cannot be unregistered.
    CHECK(w.api->asset_unregister(w.ctx, kWalk) == AGES_ERR_STATE);

    const uint32_t slot = ages_name_id("upper");
    const ages_montage_segment segment = {kRun, 0, 1, 0.0f, 0.0f, 1.0f, 1.0f};
    const ages_montage_section section = {ages_name_id("main"), 0.0f, -1, 0};
    ages_montage_desc md = {};
    md.size = sizeof md;
    md.version = AGES_MONTAGE_DESC_VERSION;
    md.slot_track_count = 1;
    md.segment_count = 1;
    md.section_count = 1;
    md.slot_name_ids = &slot;
    md.segments = &segment;
    md.sections = &section;
    md.blend_in_time = 0.1f;
    md.blend_out_time = 0.1f;
    md.blend_out_trigger_time = -1.0f;
    const ages_writer mw = w.montage.writer();
    CHECK(w.api->montage_cook(w.ctx, kSkel, &md, &mw) == AGES_OK);
    w.add(kMontage, w.montage);
    ages_montage_info info = {};
    info.size = sizeof info;
    info.version = AGES_MONTAGE_INFO_VERSION;
    CHECK(w.api->montage_info(w.ctx, kMontage, &info) == AGES_OK);
    CHECK_NEAR(info.duration, 1.0f, 1e-5f);

    // blend space -> slot -> output
    ages_ag_node nodes[3] = {};
    nodes[0].kind = AGES_AG_NODE_BLEND_SPACE;
    nodes[0].flags = AGES_AG_FLAG_LOOP;
    nodes[0].asset = kSpace;
    nodes[1].kind = AGES_AG_NODE_SLOT;
    nodes[1].first_input = 0;
    nodes[1].input_count = 1;
    nodes[1].name_id = slot;
    nodes[2].kind = AGES_AG_NODE_OUTPUT;
    nodes[2].first_input = 1;
    nodes[2].input_count = 1;
    for (ages_ag_node& node : nodes)
        for (int32_t& p : node.params) p = -1;
    const int32_t inputs[2] = {0, 1};
    ages_anim_graph_desc gd = {};
    gd.size = sizeof gd;
    gd.version = AGES_ANIM_GRAPH_DESC_VERSION;
    gd.node_count = 3;
    gd.input_count = 2;
    gd.nodes = nodes;
    gd.inputs = inputs;
    ages_ag_diagnostic diags[8];
    uint32_t diag_count = 0;
    const ages_writer gw = w.graph.writer();
    CHECK(w.api->graph_cook(w.ctx, kSkel, &gd, &gw, diags, 8, &diag_count) == AGES_OK);
    w.add(kGraph, w.graph);

    ages_animgraph_instance_desc id = {};
    id.size = sizeof id;
    id.version = AGES_ANIMGRAPH_INSTANCE_DESC_VERSION;
    id.graph = kGraph;
    ages_animgraph_instance instance = {};
    CHECK(w.api->instance_create(w.ctx, &id, &instance) == AGES_OK);

    ages_transform poses[kBones], root;
    const uint32_t pose_offset = 0;
    uint32_t event_count = 0;
    ages_anim_event events[16];
    ages_animgraph_frame frame = {};
    frame.size = sizeof frame;
    frame.version = AGES_ANIMGRAPH_FRAME_VERSION;
    frame.dt = 1.0f / 30.0f;
    frame.instances = &instance;
    frame.instance_count = 1;
    frame.poses = poses;
    frame.pose_offsets = &pose_offset;
    frame.root_motion = &root;
    frame.events = events;
    frame.event_counts = &event_count;
    frame.max_events_per_instance = 16;
    w.api->evaluate_range(w.ctx, &frame, 0, 1, 0);

    ages_animgraph_montage_cmd play = {};
    play.instance = instance;
    play.montage = kMontage;
    play.command = AGES_MONTAGE_CMD_PLAY;
    play.rate = 1.0f;
    play.blend_time = -1.0f;
    uint32_t failed = 0;
    CHECK(w.api->montage_commands(w.ctx, &play, 1, &failed) == AGES_OK && failed == 0);

    bool started = false, blending_out = false, ended = false;
    for (int i = 0; i < 60; ++i) {
        w.api->evaluate_range(w.ctx, &frame, 0, 1, 0);
        for (uint32_t e = 0; e < event_count && e < 16; ++e) {
            started = started || events[e].kind == AGES_AG_EVENT_MONTAGE_STARTED;
            blending_out = blending_out || events[e].kind == AGES_AG_EVENT_MONTAGE_BLENDING_OUT;
            ended = ended || events[e].kind == AGES_AG_EVENT_MONTAGE_ENDED;
        }
    }
    CHECK(started && blending_out && ended);

    // Save, run on, load, run again: the same pose.
    Blob state;
    const ages_writer stw = state.writer();
    CHECK(w.desc->state_save(w.ctx, &stw) == AGES_OK);
    w.api->evaluate_range(w.ctx, &frame, 0, 1, 0);
    ages_transform expect[kBones];
    memcpy(expect, poses, sizeof expect);
    CHECK(w.desc->state_load(w.ctx, state.data, state.size) == AGES_OK);
    w.api->evaluate_range(w.ctx, &frame, 0, 1, 0);
    CHECK(memcmp(expect, poses, sizeof expect) == 0);
}

// The filtered branch takes the layer's pose; every other bone keeps the base.
void test_layered_branch()
{
    constexpr ages_asset_id kSwing = 7;
    World base_world, layer_world, world;
    Blob swing_a, swing_b, base_blob, layer_blob, both_blob;
    layer_world.clip(kSwing, swing_a, 1.0f, 1.0f);
    world.clip(kSwing, swing_b, 1.0f, 1.0f);

    ages_ag_node single[2] = {node(AGES_AG_NODE_CLIP), node(AGES_AG_NODE_OUTPUT, 0, 1)};
    single[0].asset = kWalk;
    const int32_t single_inputs[1] = {0};
    ages_anim_graph_desc one = {};
    one.size = sizeof one;
    one.version = AGES_ANIM_GRAPH_DESC_VERSION;
    one.node_count = 2;
    one.input_count = 1;
    one.nodes = single;
    one.inputs = single_inputs;
    Player base(base_world, one, base_blob);
    single[0].asset = kSwing;
    Player layer(layer_world, one, layer_blob);

    ages_ag_node nodes[4] = {node(AGES_AG_NODE_CLIP), node(AGES_AG_NODE_CLIP),
                             node(AGES_AG_NODE_LAYERED, 0, 2), node(AGES_AG_NODE_OUTPUT, 2, 1)};
    nodes[0].asset = kWalk;
    nodes[1].asset = kSwing;
    const int32_t inputs[3] = {0, 1, 2};
    const int32_t weight_param = -1;  // full weight
    const ages_ag_bone_filter filter = {2, 0, 2, 0};
    ages_anim_graph_desc two = one;
    two.node_count = 4;
    two.input_count = 3;
    two.nodes = nodes;
    two.inputs = inputs;
    two.bone_filter_count = 1;
    two.bone_filters = &filter;
    two.int_count = 1;
    two.ints = &weight_param;
    Player both(world, two, both_blob);

    base.run(0.1f);
    layer.run(0.1f);
    both.run(0.1f);

    const auto alignment = [](const ages_quat& a, const ages_quat& b) {
        const float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
        return d * d;
    };
    for (uint32_t bone = 1; bone < kBones; ++bone) {
        const bool filtered = bone == 2 || bone == 5 || bone == 6;
        if (filtered) CHECK(alignment(base.poses[bone].rot, layer.poses[bone].rot) < 0.999f);
        const ages_transform& expect = filtered ? layer.poses[bone] : base.poses[bone];
        CHECK_NEAR(alignment(both.poses[bone].rot, expect.rot), 1.0f, 1e-5f);
    }
}

// walk clip -> one bone controller on `bone` -> output, run for one frame.
void run_control(World& world, int32_t kind, int32_t bone, const ages_vec3& vector, const ages_vec3& pole,
                 ages_transform* out)
{
    ages_ag_node nodes[3] = {node(AGES_AG_NODE_CLIP), node(kind, 0, 1), node(AGES_AG_NODE_OUTPUT, 1, 1)};
    nodes[0].asset = kWalk;
    nodes[1].values[0] = 1.0f;  // alpha
    nodes[1].values[1] = vector.x;
    nodes[1].values[2] = vector.y;
    nodes[1].values[3] = vector.z;
    const int32_t inputs[2] = {0, 1};
    const float floats[3] = {pole.x, pole.y, pole.z};
    ages_anim_graph_desc desc = {};
    desc.size = sizeof desc;
    desc.version = AGES_ANIM_GRAPH_DESC_VERSION;
    desc.node_count = 3;
    desc.input_count = 2;
    desc.int_count = 1;
    desc.float_count = 3;
    desc.nodes = nodes;
    desc.inputs = inputs;
    desc.ints = &bone;
    desc.floats = floats;
    Blob blob;
    Player p(world, desc, blob);
    p.run(0.1f);
    memcpy(out, p.poses, sizeof p.poses);
}

void test_bone_controllers()
{
    const ages_vec3 zero = {0.0f, 0.0f, 0.0f};
    ages_transform base[kBones], moved[kBones], reached[kBones];

    // No offset leaves the clip pose; an offset adds to one bone's local position.
    const ages_vec3 offset = {0.1f, 0.2f, 0.3f};
    World a, b, c;
    run_control(a, AGES_AG_NODE_BONE_MODIFY, 3, zero, zero, base);
    run_control(b, AGES_AG_NODE_BONE_MODIFY, 3, offset, zero, moved);
    CHECK_NEAR(moved[3].pos.x - base[3].pos.x, offset.x, 1e-5f);
    CHECK_NEAR(moved[3].pos.y - base[3].pos.y, offset.y, 1e-5f);
    CHECK_NEAR(moved[3].pos.z - base[3].pos.z, offset.z, 1e-5f);
    CHECK_NEAR(moved[4].pos.x, base[4].pos.x, 1e-6f);

    // Two-bone IK on the chain 1 -> 3 -> 7: the tip reaches a target in range.
    const auto model = [&](const ages_transform* pose, int32_t bone) {
        Transform m = Transform::from(pose[bone]);
        for (int32_t q = c.ps.parents[bone]; q >= 0; q = c.ps.parents[q]) m = m * Transform::from(pose[q]);
        return m;
    };
    const Transform top = model(base, 1);
    const ages_vec3 target = {top.t.x + 0.2f, top.t.y + 0.2f, top.t.z + 0.1f};
    const ages_vec3 pole = {top.t.x, top.t.y, top.t.z + 1.0f};
    run_control(c, AGES_AG_NODE_TWO_BONE_IK, 7, target, pole, reached);
    const Transform tip = model(reached, 7);
    CHECK_NEAR(tip.t.x, target.x, 1e-4f);
    CHECK_NEAR(tip.t.y, target.y, 1e-4f);
    CHECK_NEAR(tip.t.z, target.z, 1e-4f);
}

// (swing - walk) added back onto walk is swing again.
void test_additive_round_trip()
{
    constexpr ages_asset_id kSwing = 7;
    World plain, world;
    Blob swing_a, swing_b, plain_blob, sum_blob;
    plain.clip(kSwing, swing_a, 1.0f, 1.0f);
    world.clip(kSwing, swing_b, 1.0f, 1.0f);

    ages_ag_node single[2] = {node(AGES_AG_NODE_CLIP), node(AGES_AG_NODE_OUTPUT, 0, 1)};
    single[0].asset = kSwing;
    const int32_t single_inputs[1] = {0};
    ages_anim_graph_desc one = {};
    one.size = sizeof one;
    one.version = AGES_ANIM_GRAPH_DESC_VERSION;
    one.node_count = 2;
    one.input_count = 1;
    one.nodes = single;
    one.inputs = single_inputs;
    Player swing(plain, one, plain_blob);

    ages_ag_node nodes[5] = {node(AGES_AG_NODE_CLIP), node(AGES_AG_NODE_CLIP),
                             node(AGES_AG_NODE_MAKE_ADDITIVE, 0, 2), node(AGES_AG_NODE_ADDITIVE, 2, 2),
                             node(AGES_AG_NODE_OUTPUT, 4, 1)};
    nodes[0].asset = kWalk;
    nodes[1].asset = kSwing;
    nodes[3].values[0] = 1.0f;  // alpha
    const int32_t inputs[5] = {1, 0, 0, 2, 3};
    ages_anim_graph_desc sum = one;
    sum.node_count = 5;
    sum.input_count = 5;
    sum.nodes = nodes;
    sum.inputs = inputs;
    Player both(world, sum, sum_blob);

    swing.run(0.1f);
    both.run(0.1f);
    for (uint32_t bone = 1; bone < kBones; ++bone) {
        const ages_quat& a = both.poses[bone].rot;
        const ages_quat& b = swing.poses[bone].rot;
        const float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
        CHECK_NEAR(d * d, 1.0f, 1e-5f);
    }
}

}  // namespace

int main()
{
    test_blend_space_and_montage();
    test_layered_branch();
    test_bone_controllers();
    test_additive_round_trip();
    printf("ok\n");
    return 0;
}
