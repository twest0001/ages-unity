// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The AGIN chunk: the handle pool, then every instance in id order (graph, user
// data, curve ids, array sizes, parameters, node, blend and machine state, sync
// groups, montages). Everything loaded is checked: a state blob is untrusted.
#include <string.h>

#include "ages/animcore/math.hpp"
#include "ages/core/blob.hpp"
#include "context.hpp"

namespace ages {
namespace animgraph {
namespace {

constexpr uint32_t kInstancesVersion = 1;

struct Sizes {
    uint32_t params, nodes, floats, spaces, machines;
};

Sizes sizes_of(const GraphRuntime& g)
{
    return {g.view.param_count, g.view.node_count, g.float_count, g.space_count, g.view.machine_count};
}

bool save_instance(BlobWriter& w, const Instance& in, const GraphRuntime& g)
{
    const Sizes s = sizes_of(g);
    return w.put(in.graph) && w.put(in.user_data) && w.put(in.curve_count) && w.put(s) &&
           w.write(in.curve_ids, uint64_t(in.curve_count) * sizeof *in.curve_ids) &&
           w.write(in.curves, uint64_t(in.curve_count) * sizeof *in.curves) &&
           w.write(in.params, uint64_t(s.params) * sizeof *in.params) &&
           w.write(in.nodes, uint64_t(s.nodes) * sizeof *in.nodes) &&
           w.write(in.node_floats, uint64_t(s.floats) * sizeof *in.node_floats) &&
           w.write(in.spaces, uint64_t(s.spaces) * sizeof *in.spaces) &&
           w.write(in.machines, uint64_t(s.machines) * sizeof *in.machines) &&
           w.write(in.sync, sizeof in.sync) && w.write(&in.montages, sizeof in.montages);
}

bool valid_machines(const Instance& in, const GraphRuntime& g)
{
    for (uint32_t i = 0; i < g.view.machine_count; ++i) {
        const MachineState& m = in.machines[i];
        const uint32_t states = g.view.machines[i].state_count;
        if (m.active >= states || m.count > AGES_ANIMGRAPH_MAX_ACTIVE_TRANSITIONS) return false;
        for (uint32_t k = 0; k < m.count; ++k) {
            const ActiveTransition& t = m.running[k];
            if (t.from >= states || t.to >= states || t.transition >= g.view.transition_count ||
                !(t.duration >= 0.0f) || !(t.elapsed >= 0.0f))
                return false;
        }
    }
    return true;
}

bool valid_montages(const Context& c, const MontageSet& set, uint64_t skeleton_hash)
{
    if (set.count > AGES_ANIMGRAPH_MAX_MONTAGES) return false;
    for (uint32_t i = 0; i < set.count; ++i) {
        const Montage& m = set.items[i];
        ages_montage_info info = {};
        info.size = sizeof info; // montage_query refuses an unsized struct
        const anim::Asset* a = c.registry.find(m.montage);
        if (!a || a->magic != AGES_ASSET_MONTAGE ||
            asset_skeleton_hash(c.registry, m.montage) != skeleton_hash ||
            montage_query(c.registry, m.montage, &info) < 0 || m.section >= info.section_count)
            return false;
        if (!anim::finitef(m.position) || !anim::finitef(m.previous) || !anim::finitef(m.rate) ||
            !(m.weight >= 0.0f && m.weight <= 1.0f) || !anim::finitef(m.alpha) ||
            !anim::finitef(m.start_weight) || !anim::finitef(m.blend_time))
            return false;
        for (uint32_t s = 0; s < info.section_count && s < AGES_ANIMGRAPH_MAX_SECTIONS; ++s)
            if (m.next[s] >= 0 && uint32_t(m.next[s]) >= info.section_count) return false;
    }
    return true;
}

ages_result load_instance(Context& c, BlobReader& r, uint32_t index)
{
    ages_asset_id graph = 0;
    uint64_t user_data = 0;
    uint32_t curve_count = 0;
    Sizes s = {};
    ages_result res;
    if ((res = r.get(&graph)) < 0 || (res = r.get(&user_data)) < 0 || (res = r.get(&curve_count)) < 0 ||
        (res = r.get(&s)) < 0)
        return res;
    const GraphRuntime* g = graph_runtime(c, graph);
    if (!g) return AGES_ERR_NOT_FOUND;
    const Sizes now = sizes_of(*g);
    if (memcmp(&s, &now, sizeof s) != 0) return AGES_ERR_VERSION;
    if (curve_count > AGES_ANIM_MAX_CURVES) return AGES_ERR_CORRUPT_DATA;

    if (!reserve_scratch(c, *g, curve_count)) return AGES_ERR_OUT_OF_MEMORY;
    Instance* in = instance_alloc(c, *g, curve_count);
    if (!in) return AGES_ERR_OUT_OF_MEMORY;
    c.instances[index] = in;  // destroy_instances frees it on any failure below
    in->graph = graph;
    in->user_data = user_data;
    if ((res = r.read(in->curve_ids, uint64_t(curve_count) * sizeof *in->curve_ids)) < 0 ||
        (res = r.read(in->curves, uint64_t(curve_count) * sizeof *in->curves)) < 0 ||
        (res = r.read(in->params, uint64_t(s.params) * sizeof *in->params)) < 0 ||
        (res = r.read(in->nodes, uint64_t(s.nodes) * sizeof *in->nodes)) < 0 ||
        (res = r.read(in->node_floats, uint64_t(s.floats) * sizeof *in->node_floats)) < 0 ||
        (res = r.read(in->spaces, uint64_t(s.spaces) * sizeof *in->spaces)) < 0 ||
        (res = r.read(in->machines, uint64_t(s.machines) * sizeof *in->machines)) < 0 ||
        (res = r.read(in->sync, sizeof in->sync)) < 0 ||
        (res = r.read(&in->montages, sizeof in->montages)) < 0)
        return res;

    for (uint32_t i = 0; i < curve_count; ++i)
        if (!anim::finitef(in->curves[i])) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < s.params; ++i)
        if (!anim::finitef(in->params[i])) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < s.floats; ++i)
        if (!anim::finitef(in->node_floats[i])) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < s.spaces; ++i)
        if (in->spaces[i].count > kMaxBlendSpaceActive) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < s.nodes; ++i) {
        const NodeState& n = in->nodes[i];
        if (!anim::finitef(n.time) || !anim::finitef(n.weight) || !anim::finitef(n.elapsed) ||
            !anim::finitef(n.duration) || n.active_input < 0 ||
            uint32_t(n.active_input) >= AGES_ANIMGRAPH_MAX_NODE_INPUTS)
            return AGES_ERR_CORRUPT_DATA;
    }
    if (!valid_machines(*in, *g) || !valid_montages(c, in->montages, g->view.skeleton_hash))
        return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

ages_result load_chunks(Context& c, const void* blob, uint64_t size)
{
    BlobReader r;
    ages_result res = r.open(blob, size, AGES_ANIMGRAPH_SYSTEM_NAME);
    if (res < 0) return res;
    if (r.schema() != AGES_ANIMGRAPH_STATE_SCHEMA) return AGES_ERR_VERSION;
    bool seen = false;
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag == AGES_ANIMGRAPH_CHUNK_INSTANCES && chunk.version == kInstancesVersion && !seen) {
            if ((res = c.pool.load(r)) < 0) return res;
            if (!c.instances.resize(c.pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
            for (uint32_t n = 0; n < c.pool.size(); ++n)
                if ((res = load_instance(c, r, c.pool.index_at(n))) < 0) return res;
            seen = true;
        } else if (chunk.flags & AGES_CHUNK_REQUIRED) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    return seen ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result state_save(Context& c, const ages_writer* out)
{
    if (!out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter w(c.host, AGES_ANIMGRAPH_SYSTEM_NAME, AGES_ANIMGRAPH_STATE_SCHEMA);
    if (!w.begin_chunk(AGES_ANIMGRAPH_CHUNK_INSTANCES, kInstancesVersion, AGES_CHUNK_REQUIRED) ||
        !c.pool.save(w))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t n = 0; n < c.pool.size(); ++n) {
        const Instance& in = *c.instances[c.pool.index_at(n)];
        const GraphRuntime* g = graph_runtime(c, in.graph);
        if (!g) return AGES_ERR_INTERNAL;
        if (!save_instance(w, in, *g)) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (!w.end_chunk()) return AGES_ERR_OUT_OF_MEMORY;
    return w.finish(out);
}

ages_result state_load(Context& c, const void* blob, uint64_t size)
{
    if (!blob) return AGES_ERR_INVALID_ARG;
    destroy_instances(c);
    const ages_result r = load_chunks(c, blob, size);
    if (r < 0) destroy_instances(c);
    return r;
}

}  // namespace animgraph
}  // namespace ages
