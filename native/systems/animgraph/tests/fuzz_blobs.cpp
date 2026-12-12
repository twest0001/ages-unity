// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Damaged blend space, montage and graph blobs with a repaired content hash, and
// damaged state blobs, must be refused or work without a crash.
#include "graph_test.hpp"

using namespace graph_test;

namespace {

uint32_t next_random(uint32_t* state)
{
    *state ^= *state << 13;
    *state ^= *state >> 17;
    *state ^= *state << 5;
    return *state;
}

// Changes one body byte at a time, repairs the hash and tries to register the
// result; `use` runs on each blob the library accepts and leaves it unused again.
template <class Use>
void mutate_blobs(World& w, ages_asset_id id, const Blob& blob, uint32_t seed, Use use)
{
    uint8_t* copy = static_cast<uint8_t*>(malloc(blob.size));
    uint32_t random = seed;
    const uint64_t body = blob.size - sizeof(ages_asset_header);
    for (int i = 0; i < 20000; ++i) {
        memcpy(copy, blob.data, blob.size);
        copy[sizeof(ages_asset_header) + next_random(&random) % body] = uint8_t(next_random(&random));
        ages_asset_header header;
        memcpy(&header, copy, sizeof header);
        header.content_hash = fnv1a64(copy + sizeof header, body);
        memcpy(copy, &header, sizeof header);
        if (w.api->asset_register(w.ctx, id, copy, blob.size, AGES_ASSET_REG_COPY) != AGES_OK) continue;
        use();
        CHECK(w.api->asset_unregister(w.ctx, id) == AGES_OK);
    }
    free(copy);
}

void test_blend_space_blobs()
{
    World w;
    const ages_blend_sample samples[3] = {{kWalk, 0, 0, 1, 0}, {kRun, 1, 0, 1, 0}, {kWalk, 0, 1, 1, 0}};
    ages_blend_space_desc bs = {};
    bs.size = sizeof bs;
    bs.version = AGES_BLEND_SPACE_DESC_VERSION;
    bs.dimensions = 2;
    bs.axis_x.max_value = 1.0f;
    bs.axis_y.max_value = 1.0f;
    bs.sample_count = 3;
    bs.samples = samples;
    const ages_writer out = w.space.writer();
    CHECK(w.api->blend_space_cook(w.ctx, kSkel, &bs, &out) == AGES_OK);

    mutate_blobs(w, kSpace, w.space, 12345, [&] {
        ages_blend_weight weights[8];
        uint32_t n = 0;
        w.api->blend_space_weights(w.ctx, kSpace, 0.3f, 0.3f, weights, 8, &n);
    });
}

void test_montage_blobs()
{
    World w;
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
    const ages_writer out = w.montage.writer();
    CHECK(w.api->montage_cook(w.ctx, kSkel, &md, &out) == AGES_OK);

    // clip -> slot -> output, to play whatever montage is accepted.
    ages_ag_node nodes[3] = {node(AGES_AG_NODE_CLIP), node(AGES_AG_NODE_SLOT, 0, 1),
                             node(AGES_AG_NODE_OUTPUT, 1, 1)};
    nodes[0].asset = kWalk;
    nodes[1].name_id = slot;
    const int32_t inputs[2] = {0, 1};
    ages_anim_graph_desc desc = {};
    desc.size = sizeof desc;
    desc.version = AGES_ANIM_GRAPH_DESC_VERSION;
    desc.node_count = 3;
    desc.input_count = 2;
    desc.nodes = nodes;
    desc.inputs = inputs;
    Blob graph;
    Player p(w, desc, graph);

    mutate_blobs(w, kMontage, w.montage, 4321, [&] {
        ages_animgraph_montage_cmd play = {};
        play.instance = p.instance;
        play.montage = kMontage;
        play.command = AGES_MONTAGE_CMD_PLAY;
        play.rate = 1.0f;
        play.blend_time = -1.0f;
        uint32_t failed = 0;
        w.api->montage_commands(w.ctx, &play, 1, &failed);
        for (int k = 0; k < 4; ++k) p.run(0.4f);
        CHECK(w.api->instance_reset(w.ctx, p.instance) == AGES_OK);
    });
}

// Two clips under a state machine, one clip layered over a branch of it.
void test_graph_blobs()
{
    World w;
    ages_ag_node nodes[5] = {node(AGES_AG_NODE_CLIP), node(AGES_AG_NODE_CLIP),
                             node(AGES_AG_NODE_STATE_MACHINE), node(AGES_AG_NODE_LAYERED, 0, 2),
                             node(AGES_AG_NODE_OUTPUT, 2, 1)};
    nodes[0].asset = kWalk;
    nodes[1].asset = kRun;
    const int32_t inputs[3] = {2, 1, 3};
    const ages_ag_param param = {ages_name_id("speed"), AGES_AG_PARAM_FLOAT, 1.0f};
    const ages_ag_machine machine = {ages_name_id("loco"), 0, 2, 0, 0, 0};
    const ages_ag_state states[2] = {{ages_name_id("walk"), 0, 0, 1, 0}, {ages_name_id("run"), 1, 1, 0, 0}};
    ages_ag_transition transition = {};
    transition.to_state = 1;
    transition.condition_count = 1;
    transition.duration = 0.2f;
    ages_ag_condition condition = {};
    condition.kind = AGES_AG_COND_PARAM;
    condition.op = AGES_AG_OP_GT;
    condition.value = 0.5f;
    const ages_ag_bone_filter filter = {3, 0, 2, 2};
    const int32_t weight_param = -1;
    ages_anim_graph_desc desc = {};
    desc.size = sizeof desc;
    desc.version = AGES_ANIM_GRAPH_DESC_VERSION;
    desc.param_count = 1;
    desc.node_count = 5;
    desc.input_count = 3;
    desc.machine_count = 1;
    desc.state_count = 2;
    desc.transition_count = 1;
    desc.condition_count = 1;
    desc.bone_filter_count = 1;
    desc.int_count = 1;
    desc.params = &param;
    desc.nodes = nodes;
    desc.inputs = inputs;
    desc.machines = &machine;
    desc.states = states;
    desc.transitions = &transition;
    desc.conditions = &condition;
    desc.bone_filters = &filter;
    desc.ints = &weight_param;
    ages_ag_diagnostic diags[8];
    uint32_t diag_count = 0;
    const ages_writer out = w.graph.writer();
    CHECK(w.api->graph_cook(w.ctx, kSkel, &desc, &out, diags, 8, &diag_count) == AGES_OK);

    mutate_blobs(w, kGraph, w.graph, 777, [&] {
        ages_animgraph_instance_desc id = {};
        id.size = sizeof id;
        id.version = AGES_ANIMGRAPH_INSTANCE_DESC_VERSION;
        id.graph = kGraph;
        ages_animgraph_instance instance = {};
        if (w.api->instance_create(w.ctx, &id, &instance) != AGES_OK) return;
        ages_transform poses[kBones], root;
        const uint32_t pose_offset = 0;
        ages_animgraph_frame frame = {};
        frame.size = sizeof frame;
        frame.version = AGES_ANIMGRAPH_FRAME_VERSION;
        frame.dt = 0.1f;
        frame.instances = &instance;
        frame.instance_count = 1;
        frame.poses = poses;
        frame.pose_offsets = &pose_offset;
        frame.root_motion = &root;
        for (int k = 0; k < 3; ++k) w.api->evaluate_range(w.ctx, &frame, 0, 1, 0);
        CHECK(w.api->instance_destroy(w.ctx, instance) == AGES_OK);
    });
}

void test_state_blobs()
{
    World w;
    ages_ag_node nodes[2] = {node(AGES_AG_NODE_CLIP), node(AGES_AG_NODE_OUTPUT, 0, 1)};
    nodes[0].asset = kWalk;
    const int32_t inputs[1] = {0};
    ages_anim_graph_desc desc = {};
    desc.size = sizeof desc;
    desc.version = AGES_ANIM_GRAPH_DESC_VERSION;
    desc.node_count = 2;
    desc.input_count = 1;
    desc.nodes = nodes;
    desc.inputs = inputs;
    Blob blob, saved;
    Player p(w, desc, blob);
    p.run(0.1f);
    const ages_writer out = saved.writer();
    CHECK(w.desc->state_save(w.ctx, &out) == AGES_OK);

    uint8_t* copy = static_cast<uint8_t*>(malloc(saved.size));
    uint32_t random = 999;
    for (int i = 0; i < 20000; ++i) {
        memcpy(copy, saved.data, saved.size);
        copy[next_random(&random) % saved.size] = uint8_t(next_random(&random));
        w.desc->state_load(w.ctx, copy, next_random(&random) % 8 == 0 ? saved.size / 2 : saved.size);
        p.run(0.1f);
    }
    free(copy);
}

}  // namespace

int main()
{
    test_blend_space_blobs();
    test_montage_blobs();
    test_graph_blobs();
    test_state_blobs();
    printf("ok\n");
    return 0;
}
