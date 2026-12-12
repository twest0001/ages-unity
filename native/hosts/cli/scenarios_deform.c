/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Deform scenario: cook a small graph, register it and a mesh, create 100
 * instances and plan every frame. swaptest compares the trace across swaps. */
#include <string.h>

#include "ages/ages_deform.h"
#include "scenarios.h"

#define INSTANCES 100u
#define PROGRAM_ID 1u
#define MESH_ID 1u

typedef struct deform_state {
    uint8_t blob[65536];
    uint64_t blob_size;
    int32_t overflow;
    ages_deform_instance instances[INSTANCES];
    ages_deform_dispatch dispatches[INSTANCES * 2];
    ages_deform_binding bindings[INSTANCES * 16];
    uint8_t constants[INSTANCES * 512];
} deform_state;

static ages_result AGES_CALL collect(void* user, const void* data, uint64_t size)
{
    deform_state* s = (deform_state*)user;
    if (size > sizeof s->blob - s->blob_size) {
        s->overflow = 1;
        return AGES_ERR_BUFFER_TOO_SMALL;
    }
    memcpy(s->blob + s->blob_size, data, size);
    s->blob_size += size;
    return AGES_OK;
}

/* "ReadPosition" -> kernel "In" -> "Out" -> "WritePosition". */
static ages_result cook(const ages_deform_api* api, ages_plugin_ctx* ctx, deform_state* s)
{
    static const char text[] = "ReadPositionInOutWritePositionVertexKERNEL { Out(Index, In(Index)); }";
    const ages_deform_graph graph = {1, AGES_DEFORM_GRAPH_UPDATE, 0, 3};
    ages_deform_node nodes[3];
    ages_deform_pin pins[4];
    const ages_deform_link links[2] = {{0, 1}, {2, 3}};
    static const uint32_t names[4][2] = {{0, 12}, {12, 2}, {14, 3}, {17, 13}};
    ages_deform_graph_desc desc;
    ages_deform_cooked cooked;
    ages_writer writer;
    ages_result r;
    uint32_t i;

    memset(nodes, 0, sizeof nodes);
    memset(pins, 0, sizeof pins);
    memset(&desc, 0, sizeof desc);
    nodes[0].id = 1;
    nodes[0].kind = AGES_DEFORM_NODE_INTERFACE;
    nodes[0].di = AGES_DEFORM_DI_MESH;
    nodes[0].pin_count = 1;
    nodes[1].id = 2;
    nodes[1].kind = AGES_DEFORM_NODE_KERNEL;
    nodes[1].first_pin = 1;
    nodes[1].pin_count = 2;
    nodes[1].domain_offset = 30;
    nodes[1].domain_length = 6;
    nodes[1].source_offset = 36;
    nodes[1].source_length = (uint32_t)(sizeof text - 1 - 36);
    nodes[2].id = 3;
    nodes[2].kind = AGES_DEFORM_NODE_INTERFACE;
    nodes[2].di = AGES_DEFORM_DI_OUTPUT;
    nodes[2].first_pin = 3;
    nodes[2].pin_count = 1;
    for (i = 0; i < 4; ++i) {
        pins[i].id = i + 1;
        pins[i].direction = (i == 0 || i == 2) ? AGES_DEFORM_PIN_OUTPUT : AGES_DEFORM_PIN_INPUT;
        pins[i].type = AGES_DEFORM_TYPE_FLOAT3;
        pins[i].name_offset = names[i][0];
        pins[i].name_length = names[i][1];
        pins[i].domain_offset = 30;
        pins[i].domain_length = 6;
    }
    desc.size = sizeof desc;
    desc.version = AGES_DEFORM_GRAPH_DESC_VERSION;
    desc.graph_count = 1;
    desc.node_count = 3;
    desc.pin_count = 4;
    desc.link_count = 2;
    desc.graphs = &graph;
    desc.nodes = nodes;
    desc.pins = pins;
    desc.links = links;
    desc.text = text;
    desc.text_size = sizeof text - 1;

    r = api->cook(ctx, &desc, &cooked);
    if (r != AGES_OK) return r;
    s->blob_size = 0;
    writer.user = s;
    writer.write = collect;
    r = api->cooked_serialize(ctx, cooked, &writer);
    api->cooked_destroy(ctx, cooked);
    return s->overflow ? AGES_ERR_BUFFER_TOO_SMALL : r;
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    static const ages_vec3 positions[3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    static const uint32_t indices[3] = {0, 1, 2};
    const ages_deform_api* api = (const ages_deform_api*)target->api;
    deform_state* s = (deform_state*)state;
    ages_deform_mesh_desc mesh;
    ages_result r;
    (void)env;
    /* Cooked once; every later image gets the same bytes. */
    if (!s->blob_size) {
        r = cook(api, target->ctx, s);
        if (r != AGES_OK) return r;
    }
    r = api->program_register(target->ctx, PROGRAM_ID, s->blob, s->blob_size);
    if (r != AGES_OK) return r;
    memset(&mesh, 0, sizeof mesh);
    mesh.size = sizeof mesh;
    mesh.version = AGES_DEFORM_MESH_DESC_VERSION;
    mesh.vertex_count = 3;
    mesh.index_count = 3;
    mesh.positions = positions;
    mesh.indices = indices;
    return api->mesh_register(target->ctx, MESH_ID, &mesh);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    const ages_deform_api* api = (const ages_deform_api*)env->system.api;
    deform_state* s = (deform_state*)state;
    const ages_deform_vertex_layout layout = {12, 0, AGES_DEFORM_NO_ATTRIBUTE, AGES_DEFORM_NO_ATTRIBUTE,
                                              AGES_DEFORM_NO_ATTRIBUTE, 0};
    uint32_t i;
    for (i = 0; i < INSTANCES; ++i) {
        ages_result r = api->instance_create(env->system.ctx, PROGRAM_ID, MESH_ID, &s->instances[i]);
        if (r == AGES_OK) r = api->instance_set_output_layout(env->system.ctx, s->instances[i], &layout);
        if (r != AGES_OK) return r;
    }
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    const ages_deform_api* api = (const ages_deform_api*)env->system.api;
    deform_state* s = (deform_state*)state;
    ages_deform_frame f;
    ages_deform_plan_counts counts;
    ages_result r;
    f.size = sizeof f;
    f.version = AGES_DEFORM_FRAME_VERSION;
    f.time = (float)env->frame / 60.0f;
    f.delta_time = 1.0f / 60.0f;
    f.frame_number = env->frame;
    f.flags = 0;
    r = api->frame_plan(env->system.ctx, &f, s->instances, INSTANCES, s->dispatches, INSTANCES * 2, s->bindings,
                        INSTANCES * 16, s->constants, (uint32_t)sizeof s->constants, &counts);
    if (r != AGES_OK) return r;
    ages_cli_trace(env, &counts, sizeof counts);
    ages_cli_trace(env, s->dispatches, counts.dispatch_count * sizeof s->dispatches[0]);
    ages_cli_trace(env, s->bindings, counts.binding_count * sizeof s->bindings[0]);
    ages_cli_trace(env, s->constants, counts.constant_bytes);
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_deform = {
    "deform", 0, sizeof(deform_state), assets, setup, frame, 0,
};
