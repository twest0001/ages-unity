// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Instances: creation, parameters, montage commands and debug readback.
#include <string.h>

#include "ages/animcore/math.hpp"
#include "context.hpp"

namespace ages {
namespace animgraph {
namespace {

// Zeroed array; count 0 is a success with a null pointer.
template <class T>
bool zalloc(const Host& host, T** out, uint32_t count)
{
    *out = nullptr;
    if (!count) return true;
    *out = host.alloc<T>(count, AGES_MEM_STATE);
    if (!*out) return false;
    memset(static_cast<void*>(*out), 0, size_t(count) * sizeof(T));
    return true;
}

void reset_state(Instance& in, const GraphRuntime& g)
{
    const GraphView& v = g.view;
    for (uint32_t i = 0; i < v.param_count; ++i) in.params[i] = v.params[i].default_value;
    memset(in.nodes, 0, size_t(v.node_count) * sizeof *in.nodes);
    if (in.curve_count) memset(in.curves, 0, size_t(in.curve_count) * sizeof *in.curves);
    if (g.float_count) memset(in.node_floats, 0, size_t(g.float_count) * sizeof *in.node_floats);
    if (g.space_count) memset(in.spaces, 0, size_t(g.space_count) * sizeof *in.spaces);
    for (uint32_t i = 0; i < v.machine_count; ++i) {
        memset(&in.machines[i], 0, sizeof in.machines[i]);
        in.machines[i].active = v.machines[i].entry_state;
    }
    memset(in.sync, 0, sizeof in.sync);
    memset(&in.montages, 0, sizeof in.montages);
}

int32_t find_param(const GraphView& v, uint32_t name_id)
{
    for (uint32_t i = 0; i < v.param_count; ++i)
        if (v.params[i].name_id == name_id) return int32_t(i);
    return -1;
}

}  // namespace

Instance* instance_alloc(Context& c, const GraphRuntime& g, uint32_t curve_count)
{
    Instance* in = nullptr;
    if (!zalloc(c.host, &in, 1)) return nullptr;
    in->curve_count = curve_count;
    const GraphView& v = g.view;
    if (!zalloc(c.host, &in->curve_ids, curve_count) || !zalloc(c.host, &in->curves, curve_count) ||
        !zalloc(c.host, &in->params, v.param_count) ||
        !zalloc(c.host, &in->nodes, v.node_count) || !zalloc(c.host, &in->node_floats, g.float_count) ||
        !zalloc(c.host, &in->spaces, g.space_count) || !zalloc(c.host, &in->machines, v.machine_count)) {
        instance_free(c, in);
        return nullptr;
    }
    return in;
}

void instance_free(Context& c, Instance* in)
{
    if (!in) return;
    c.host.free(in->curve_ids);
    c.host.free(in->curves);
    c.host.free(in->params);
    c.host.free(in->nodes);
    c.host.free(in->node_floats);
    c.host.free(in->spaces);
    c.host.free(in->machines);
    c.host.free(in);
}

void destroy_instances(Context& c)
{
    for (uint32_t i = 0; i < c.instances.size(); ++i) instance_free(c, c.instances[i]);
    c.instances.clear();
    c.pool.clear();
}

uint32_t instance_uses(const Context& c, ages_asset_id asset)
{
    uint32_t uses = 0;
    for (uint32_t i = 0; i < c.instances.size(); ++i) {
        const Instance* in = c.instances[i];
        if (!in) continue;
        bool used = in->graph == asset;
        for (uint32_t k = 0; k < in->montages.count && !used; ++k)
            used = in->montages.items[k].montage == asset;
        if (used) ++uses;
    }
    return uses;
}

ages_result instance_create(Context& c, const ages_animgraph_instance_desc* desc, ages_animgraph_instance* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (!desc || desc->size < sizeof *desc || desc->flags != 0 || desc->curve_count > AGES_ANIM_MAX_CURVES ||
        (desc->curve_count && !desc->curve_name_ids))
        return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_ANIMGRAPH_INSTANCE_DESC_VERSION) return AGES_ERR_VERSION;
    const GraphRuntime* g = graph_runtime(c, desc->graph);
    if (!g) return AGES_ERR_NOT_FOUND;
    if (!reserve_scratch(c, *g, desc->curve_count)) return AGES_ERR_OUT_OF_MEMORY;
    Instance* in = instance_alloc(c, *g, desc->curve_count);
    if (!in) return AGES_ERR_OUT_OF_MEMORY;
    in->graph = desc->graph;
    in->user_data = desc->user_data;
    if (desc->curve_count)
        memcpy(in->curve_ids, desc->curve_name_ids, size_t(desc->curve_count) * sizeof(uint32_t));
    reset_state(*in, *g);

    const uint64_t id = c.pool.alloc();
    if (!id) {
        instance_free(c, in);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    if (c.instances.size() < c.pool.slot_count() && !c.instances.resize(c.pool.slot_count())) {
        c.pool.free(id);
        instance_free(c, in);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    c.instances[HandlePool::index(id)] = in;
    out->id = id;
    return AGES_OK;
}

ages_result instance_destroy(Context& c, ages_animgraph_instance instance)
{
    Instance* in = find_instance(c, instance.id);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    c.instances[HandlePool::index(instance.id)] = nullptr;
    c.pool.free(instance.id);
    instance_free(c, in);
    return AGES_OK;
}

ages_result instance_reset(Context& c, ages_animgraph_instance instance)
{
    Instance* in = find_instance(c, instance.id);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    const GraphRuntime* g = graph_runtime(c, in->graph);
    if (!g) return AGES_ERR_INTERNAL;  // unregister is refused while an instance uses the graph
    reset_state(*in, *g);
    return AGES_OK;
}

ages_result set_params(Context& c, const ages_animgraph_param_cmd* cmds, uint32_t count, uint32_t* out_failed)
{
    if (out_failed) *out_failed = 0;
    if (count && !cmds) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    uint32_t failed = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_animgraph_param_cmd& cmd = cmds[i];
        Instance* in = find_instance(c, cmd.instance.id);
        const GraphRuntime* g = in ? graph_runtime(c, in->graph) : nullptr;
        const int32_t p = g ? find_param(g->view, cmd.name_id) : -1;
        ages_result r = AGES_OK;
        if (!in)
            r = AGES_ERR_INVALID_HANDLE;
        else if (p < 0)
            r = AGES_ERR_NOT_FOUND;
        else if (!anim::finitef(cmd.value))
            r = AGES_ERR_INVALID_ARG;
        if (r < 0) {
            if (first == AGES_OK) first = r;
            ++failed;
            continue;
        }
        float value = cmd.value;
        const int32_t type = g->view.params[p].type;
        if (type == AGES_AG_PARAM_BOOL || type == AGES_AG_PARAM_TRIGGER) value = value != 0.0f ? 1.0f : 0.0f;
        in->params[p] = value;
    }
    if (out_failed) *out_failed = failed;
    return first;
}

ages_result montage_commands(Context& c, const ages_animgraph_montage_cmd* cmds, uint32_t count,
                             uint32_t* out_failed)
{
    if (out_failed) *out_failed = 0;
    if (count && !cmds) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    uint32_t failed = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_animgraph_montage_cmd& cmd = cmds[i];
        Instance* in = find_instance(c, cmd.instance.id);
        const GraphRuntime* g = in ? graph_runtime(c, in->graph) : nullptr;
        ages_result r = AGES_OK;
        if (!g)
            r = AGES_ERR_INVALID_HANDLE;
        else if (cmd.command < AGES_MONTAGE_CMD_PLAY || cmd.command > AGES_MONTAGE_CMD_SET_POSITION ||
                 !anim::finitef(cmd.time) || !anim::finitef(cmd.rate) || !anim::finitef(cmd.blend_time))
            r = AGES_ERR_INVALID_ARG;
        else if (cmd.montage || cmd.command != AGES_MONTAGE_CMD_STOP) {
            const anim::Asset* a = c.registry.find(cmd.montage);
            if (!a || a->magic != AGES_ASSET_MONTAGE)
                r = AGES_ERR_NOT_FOUND;
            else if (asset_skeleton_hash(c.registry, cmd.montage) != g->view.skeleton_hash)
                r = AGES_ERR_INVALID_ARG;
        }
        if (r >= 0) r = montage_command(c.registry, cmd, &in->montages);
        if (r < 0) {
            if (first == AGES_OK) first = r;
            ++failed;
        }
    }
    if (out_failed) *out_failed = failed;
    return first;
}

ages_result instance_nodes(Context& c, ages_animgraph_instance instance, ages_animgraph_node_state* out,
                           uint32_t capacity, uint32_t* out_count)
{
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const Instance* in = find_instance(c, instance.id);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    const GraphRuntime* g = graph_runtime(c, in->graph);
    if (!g) return AGES_ERR_INTERNAL;
    *out_count = g->view.node_count;
    for (uint32_t i = 0; i < g->view.node_count && i < capacity; ++i) {
        out[i].weight = in->nodes[i].weight;
        out[i].time = in->nodes[i].time;
    }
    return AGES_OK;
}

ages_result instance_machines(Context& c, ages_animgraph_instance instance, ages_animgraph_machine_state* out,
                              uint32_t capacity, uint32_t* out_count)
{
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const Instance* in = find_instance(c, instance.id);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    const GraphRuntime* g = graph_runtime(c, in->graph);
    if (!g) return AGES_ERR_INTERNAL;
    *out_count = g->view.machine_count;
    for (uint32_t i = 0; i < g->view.machine_count && i < capacity; ++i) {
        const MachineState& m = in->machines[i];
        ages_animgraph_machine_state& s = out[i];
        s.state = m.active;
        s.previous_state = m.active;
        s.transition_alpha = 1.0f;
        s.time_in_state = m.time_in_state;
        if (m.count) {
            const ActiveTransition& t = m.running[m.count - 1];
            s.previous_state = t.from;
            if (t.duration > 0.0f) s.transition_alpha = t.elapsed < t.duration ? t.elapsed / t.duration : 1.0f;
        }
    }
    return AGES_OK;
}

ages_result instance_montages(Context& c, ages_animgraph_instance instance, ages_animgraph_montage_state* out,
                              uint32_t capacity, uint32_t* out_count)
{
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const Instance* in = find_instance(c, instance.id);
    if (!in) return AGES_ERR_INVALID_HANDLE;
    *out_count = in->montages.count;
    for (uint32_t i = 0; i < in->montages.count && i < capacity; ++i)
        out[i] = montage_state(c.registry, in->montages.items[i]);
    return AGES_OK;
}

}  // namespace animgraph
}  // namespace ages
