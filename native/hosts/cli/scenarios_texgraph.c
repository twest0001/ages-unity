/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Texture graphs: three instances of constant -> invert, replanned every frame.
 * The executor only counts: after a swap it drops every pooled resource (the
 * pool is not saved), so the trace folds nothing that depends on cache state
 * except a forced plan every 16th frame. */
#include <string.h>

#include "ages/ages_texgraph.h"
#include "scenarios.h"

#define INSTANCES 3
#define GRAPH_ID 1u
#define BLOB_BYTES 272

typedef struct tg_state {
    ages_tg_instance instances[INSTANCES];
    uint32_t generation;
    uint8_t blob[BLOB_BYTES];
} tg_state;

static uint64_t fnv64(const uint8_t* p, size_t n)
{
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

/* Header 72, 2 nodes 112, 1 binding 16, 1 output 32, 0 literals, strings 8. */
static size_t build_graph(uint8_t* blob)
{
    ages_tg_graph_header h;
    ages_tg_node_def nodes[2];
    ages_tg_binding_def edge;
    ages_tg_output_def output;
    const char strings[8] = {0, 'O', 'u', 't', 0, 0, 0, 0};
    const size_t total = sizeof(h) + sizeof(nodes) + sizeof(edge) + sizeof(output) + sizeof(strings);
    uint8_t* at = blob + sizeof(h);

    memset(nodes, 0, sizeof(nodes));
    nodes[0].uid = 1;
    nodes[0].op_kind = ages_name_id("ages.tg.constant");
    nodes[0].op_version = 1;
    nodes[1].uid = 2;
    nodes[1].op_kind = ages_name_id("ages.tg.invert");
    nodes[1].op_version = 1;
    nodes[1].binding_count = 1;
    memset(&edge, 0, sizeof(edge));
    edge.kind = AGES_TG_BIND_EDGE;
    memset(&output, 0, sizeof(output));
    output.name_id = ages_name_id("Out");
    output.name_str = 1;
    output.node = 1;

    memcpy(at, nodes, sizeof(nodes));
    at += sizeof(nodes);
    memcpy(at, &edge, sizeof(edge));
    at += sizeof(edge);
    memcpy(at, &output, sizeof(output));
    at += sizeof(output);
    memcpy(at, strings, sizeof(strings));

    memset(&h, 0, sizeof(h));
    h.magic = AGES_TG_GRAPH_MAGIC;
    h.version = AGES_TG_GRAPH_VERSION;
    h.header_size = (uint32_t)sizeof(h);
    h.total_size = (uint32_t)total;
    h.node_count = 2;
    h.binding_count = 1;
    h.output_count = 1;
    h.string_bytes = (uint32_t)sizeof(strings);
    h.default_log2_width = 6;
    h.default_log2_height = 6;
    h.content_hash = fnv64(blob + sizeof(h), total - sizeof(h));
    memcpy(blob, &h, sizeof(h));
    return total;
}

static ages_result register_graph(tg_state* s, const ages_loader_binding* target)
{
    const ages_tg_api* api = (const ages_tg_api*)target->api;
    ages_cview view;
    memset(&view, 0, sizeof(view));
    view.data = s->blob;
    view.count = build_graph(s->blob);
    view.stride = 1;
    return api->graph_register(target->ctx, GRAPH_ID, view);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    (void)env;
    return register_graph((tg_state*)state, target);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    tg_state* s = (tg_state*)state;
    const ages_tg_api* api = (const ages_tg_api*)env->system.api;
    s->generation = env->system.generation;
    for (int i = 0; i < INSTANCES; ++i) {
        ages_tg_instance_desc d;
        memset(&d, 0, sizeof(d));
        d.size = sizeof(d);
        d.version = AGES_TG_INSTANCE_DESC_VERSION;
        d.graph_id = GRAPH_ID;
        d.seed = (uint32_t)i;
        const ages_result r = api->instance_create(env->system.ctx, &d, &s->instances[i]);
        if (r < 0) return r;
    }
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    tg_state* s = (tg_state*)state;
    const ages_tg_api* api = (const ages_tg_api*)env->system.api;
    const ages_tg_instance instance = s->instances[env->frame % INSTANCES];
    ages_tg_plan_request request;
    ages_tg_plan_info info;
    ages_result r;

    if (env->frame % 5 == 0) {
        r = api->instance_set_size(env->system.ctx, instance, (int32_t)(4 + env->frame % 3), 5);
        if (r < 0) return r;
    }
    memset(&request, 0, sizeof(request));
    request.size = sizeof(request);
    request.version = AGES_TG_PLAN_REQUEST_VERSION;
    request.flags = env->frame % 16 == 0 ? AGES_TG_PLAN_FORCE : 0;
    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    info.version = AGES_TG_PLAN_INFO_VERSION;
    r = api->plan_begin(env->system.ctx, instance, &request, &info);
    if (r < 0) return r;

    for (uint32_t i = 0; i < info.output_count; ++i) {
        ages_tg_plan_output o;
        r = api->plan_outputs(env->system.ctx, info.serial, i, 1, &o);
        if (r < 0) return r;
        ages_cli_trace(env, &o.width, sizeof(o.width));
        ages_cli_trace(env, &o.height, sizeof(o.height));
        ages_cli_trace(env, &o.format, sizeof(o.format));
    }
    if (request.flags) ages_cli_trace(env, &info.pass_count, sizeof(info.pass_count));
    r = api->plan_commit(env->system.ctx, info.serial, info.pass_count);
    if (r < 0) return r;
    return api->plan_end(env->system.ctx, info.serial, 0);
}

const ages_cli_scenario ages_cli_scenario_texgraph = {
    "texgraph", 0, sizeof(tg_state), assets, setup, frame, 0,
};
