// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Graph cook, register-time validation, the per-graph runtime and graph queries.
#include <string.h>

#include "context.hpp"

namespace ages {
namespace animgraph {
namespace {

// Content hash of the skeleton an asset a graph refers to was cooked for.
uint64_t referenced_skeleton(const anim::Registry& registry, const anim::Asset& a)
{
    if (a.magic == AGES_ASSET_CLIP) {
        anim::ClipView clip;
        return registry.clip(a.id, &clip) ? clip.skeleton_hash : 0;
    }
    return asset_skeleton_hash(registry, a.id);
}

// Register side: a hash stored in the blob must resolve (kind 0 = no asset).
ages_result check_hash(const anim::Registry& registry, uint64_t hash, uint32_t kind, bool optional,
                       uint64_t skeleton_hash)
{
    if (!hash) return !kind || optional ? AGES_OK : AGES_ERR_CORRUPT_DATA;
    if (!kind) return AGES_ERR_CORRUPT_DATA;
    const anim::Asset* a = registry.find_by_hash(kind, hash);
    if (!a) return AGES_ERR_NOT_FOUND;
    return referenced_skeleton(registry, *a) == skeleton_hash ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

// Cook side: turns an id into a content hash; null on success, else the problem.
const char* resolve_id(const anim::Registry& registry, ages_asset_id* value, uint32_t kind,
                       bool optional, uint64_t skeleton_hash)
{
    if (!*value) return !kind || optional ? nullptr : "this node needs an asset";
    if (!kind) return "this node takes no asset";
    const anim::Asset* a = registry.find(*value);
    if (!a) return "the asset is not registered";
    if (a->magic != kind) return "the asset is of the wrong kind";
    if (referenced_skeleton(registry, *a) != skeleton_hash) return "the asset is for another skeleton";
    *value = a->content_hash;
    return nullptr;
}

void runtime_detach(void* user, void* attachment)
{
    Context* c = static_cast<Context*>(user);
    GraphRuntime* g = static_cast<GraphRuntime*>(attachment);
    c->host.free(g->node_assets);
    c->host.free(g->transition_assets);
    c->host.free(g->node_floats_at);
    c->host.free(g->node_space);
    c->host.free(g);
}

}  // namespace

ages_result graph_register_check(void* user, const anim::Registry& registry, const void* blob,
                                 uint64_t size)
{
    (void)user;
    GraphView v;
    ages_result r = graph_open(blob, size, &v);
    if (r < 0) return r;
    const anim::Asset* skeleton = registry.find_by_hash(AGES_ASSET_SKELETON, v.skeleton_hash);
    anim::SkeletonView skel;
    if (!skeleton || !registry.skeleton(skeleton->id, &skel)) return AGES_ERR_NOT_FOUND;
    if (skel.bone_count != v.bone_count) return AGES_ERR_CORRUPT_DATA;
    Diagnostics diags = {nullptr, 0, 0, 0};
    graph_validate(v, diags);
    if (diags.errors) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < v.node_count; ++i) {
        bool optional = false;
        const uint32_t kind = node_asset_kind(v.nodes[i].kind, &optional);
        if ((r = check_hash(registry, v.nodes[i].asset, kind, optional, v.skeleton_hash)) < 0) return r;
    }
    for (uint32_t i = 0; i < v.transition_count; ++i)
        if ((r = check_hash(registry, v.transitions[i].blend_profile, AGES_ASSET_BLEND_PROFILE, true,
                            v.skeleton_hash)) < 0)
            return r;
    return AGES_OK;
}

bool graph_prepare(Context& c, ages_asset_id graph)
{
    const anim::Asset* a = c.registry.find(graph);
    GraphView v;
    if (!a || graph_open(a->blob, a->size, &v) < 0) return false;
    const anim::Asset* skeleton = c.registry.find_by_hash(AGES_ASSET_SKELETON, v.skeleton_hash);
    if (!skeleton) return false;

    GraphRuntime* g = c.host.alloc<GraphRuntime>(1, AGES_MEM_ASSET);
    if (!g) return false;
    memset(g, 0, sizeof *g);
    g->view = v;
    g->skeleton = skeleton->id;
    g->node_assets = c.host.alloc<ages_asset_id>(v.node_count, AGES_MEM_ASSET);
    g->node_floats_at = c.host.alloc<uint32_t>(v.node_count, AGES_MEM_ASSET);
    g->node_space = c.host.alloc<uint32_t>(v.node_count, AGES_MEM_ASSET);
    if (v.transition_count)
        g->transition_assets = c.host.alloc<ages_asset_id>(v.transition_count, AGES_MEM_ASSET);
    if (!g->node_assets || !g->node_floats_at || !g->node_space ||
        (v.transition_count && !g->transition_assets)) {
        runtime_detach(&c, g);
        return false;
    }

    for (uint32_t i = 0; i < v.node_count; ++i) {
        const ages_ag_node& n = v.nodes[i];
        bool optional = false;
        const uint32_t kind = node_asset_kind(n.kind, &optional);
        const anim::Asset* ref = n.asset ? c.registry.find_by_hash(kind, n.asset) : nullptr;
        g->node_assets[i] = ref ? ref->id : 0;
        g->node_floats_at[i] = g->float_count;
        g->node_space[i] = g->space_count;
        // Blend lists keep the start and the current weight of every input.
        if (n.kind == AGES_AG_NODE_BLEND_LIST) g->float_count += 2 * n.input_count;
        if (n.kind == AGES_AG_NODE_BLEND_SPACE) ++g->space_count;
        if (n.kind == AGES_AG_NODE_EXTERNAL_POSE && g->external_count < AGES_ANIMGRAPH_MAX_EXTERNAL_INPUTS)
            g->external_nodes[g->external_count++] = i;
    }
    for (uint32_t i = 0; i < v.transition_count; ++i) {
        const uint64_t hash = v.transitions[i].blend_profile;
        const anim::Asset* ref = hash ? c.registry.find_by_hash(AGES_ASSET_BLEND_PROFILE, hash) : nullptr;
        g->transition_assets[i] = ref ? ref->id : 0;
    }
    if (!c.registry.attach(graph, g, runtime_detach, &c)) {
        runtime_detach(&c, g);
        return false;
    }
    return true;
}

ages_result graph_cook(Context& c, ages_asset_id skeleton, const ages_anim_graph_desc* desc,
                       const ages_writer* out, ages_ag_diagnostic* diags, uint32_t diag_capacity,
                       uint32_t* diag_count)
{
    if (diag_count) *diag_count = 0;
    if (!desc || !out || !out->write || (diag_capacity && !diags)) return AGES_ERR_INVALID_ARG;
    if (desc->size < sizeof *desc) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_ANIM_GRAPH_DESC_VERSION) return AGES_ERR_VERSION;
    anim::SkeletonView skel;
    if (!c.registry.skeleton(skeleton, &skel)) return AGES_ERR_NOT_FOUND;

    GraphView v = GraphView();
    v.skeleton_hash = skel.content_hash;
    v.bone_count = skel.bone_count;
    v.param_count = desc->param_count;
    v.node_count = desc->node_count;
    v.input_count = desc->input_count;
    v.machine_count = desc->machine_count;
    v.state_count = desc->state_count;
    v.transition_count = desc->transition_count;
    v.condition_count = desc->condition_count;
    v.bone_filter_count = desc->bone_filter_count;
    v.int_count = desc->int_count;
    v.float_count = desc->float_count;
    v.params = desc->params;
    v.nodes = desc->nodes;
    v.inputs = desc->inputs;
    v.machines = desc->machines;
    v.states = desc->states;
    v.transitions = desc->transitions;
    v.conditions = desc->conditions;
    v.bone_filters = desc->bone_filters;
    v.ints = desc->ints;
    v.floats = desc->floats;

    Diagnostics d = {diags, diag_capacity, 0, 0};
    graph_validate(v, d);

    // Replace ids by content hashes in copies of the nodes and transitions.
    Array<ages_ag_node> nodes(c.host, AGES_MEM_TEMP);
    Array<ages_ag_transition> transitions(c.host, AGES_MEM_TEMP);
    if (!d.errors) {
        if (!nodes.append(v.nodes, v.node_count) || !transitions.append(v.transitions, v.transition_count))
            return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < v.node_count; ++i) {
            bool optional = false;
            const uint32_t kind = node_asset_kind(nodes[i].kind, &optional);
            const char* problem = resolve_id(c.registry, &nodes[i].asset, kind, optional, v.skeleton_hash);
            if (problem) d.node_error(i, problem);
        }
        for (uint32_t i = 0; i < v.transition_count; ++i) {
            const char* problem = resolve_id(c.registry, &transitions[i].blend_profile,
                                             AGES_ASSET_BLEND_PROFILE, true, v.skeleton_hash);
            if (problem) d.add(AGES_AG_DIAG_ERROR, -1, -1, -1, int32_t(i), problem);
        }
    }
    if (diag_count) *diag_count = d.count;
    if (d.errors) return AGES_ANIMGRAPH_ERR_INVALID_DESC;
    v.nodes = nodes.data();
    v.transitions = transitions.data();
    return graph_encode(c.host, v, out);
}

ages_result graph_info(Context& c, ages_asset_id graph, ages_anim_graph_info* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    const GraphRuntime* g = graph_runtime(c, graph);
    if (!g) return AGES_ERR_NOT_FOUND;
    memset(out, 0, sizeof *out);
    out->size = sizeof *out;
    out->version = AGES_ANIM_GRAPH_INFO_VERSION;
    out->skeleton_hash = g->view.skeleton_hash;
    out->bone_count = g->view.bone_count;
    out->param_count = g->view.param_count;
    out->node_count = g->view.node_count;
    out->machine_count = g->view.machine_count;
    out->external_input_count = g->external_count;
    for (uint32_t i = 0; i < g->external_count; ++i)
        out->external_name_ids[i] = g->view.nodes[g->external_nodes[i]].name_id;
    return AGES_OK;
}

ages_result graph_param(Context& c, ages_asset_id graph, uint32_t index, ages_ag_param* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    const GraphRuntime* g = graph_runtime(c, graph);
    if (!g || index >= g->view.param_count) return AGES_ERR_NOT_FOUND;
    *out = g->view.params[index];
    return AGES_OK;
}

}  // namespace animgraph
}  // namespace ages
