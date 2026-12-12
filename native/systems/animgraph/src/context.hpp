// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages_animgraph internals: the library context, what is resolved once per graph,
// and an instance's saved data.
#ifndef AGES_ANIMGRAPH_CONTEXT_HPP
#define AGES_ANIMGRAPH_CONTEXT_HPP

#include "ages/animcore/registry.hpp"
#include "ages/animcore/scratch.hpp"
#include "ages/animcore/space.hpp"
#include "ages/animgraph/core.hpp"
#include "ages/animgraph/modules.hpp"
#include "ages/core/handle_pool.hpp"
#include "graph_blob.hpp"

namespace ages {
namespace animgraph {

// ---- per graph, built at register, never saved ----------------------------

struct GraphRuntime {
    GraphView view;                    // into the registered blob
    ages_asset_id skeleton;
    ages_asset_id* node_assets;        // [node_count], 0 = none
    ages_asset_id* transition_assets;  // [transition_count], blend profiles
    uint32_t* node_floats_at;          // [node_count] into Instance::node_floats
    uint32_t* node_space;              // [node_count] into Instance::spaces
    uint32_t float_count;              // size of Instance::node_floats
    uint32_t space_count;              // blend space nodes
    uint32_t external_count;
    uint32_t external_nodes[AGES_ANIMGRAPH_MAX_EXTERNAL_INPUTS];
};

// ---- per instance, saved as is: no pointers, no padding --------------------

struct NodeState {
    float time;            // player time (seconds; normalized for blend spaces)
    float weight;          // final weight last frame
    float elapsed;         // BLEND_LIST: time into the running blend
    float duration;        // BLEND_LIST: its length; BLEND_SPACE: weighted length
    int32_t active_input;  // BLEND_LIST
    uint32_t flags;        // kNode*
};
static_assert(sizeof(NodeState) == 24, "state layout");
constexpr uint32_t kNodeRelevant = 1;  // had weight last frame
constexpr uint32_t kNodeStarted = 2;   // player time is set; clear to restart

struct ActiveTransition {
    uint32_t from, to;       // states, relative to the machine's first
    uint32_t transition;     // into GraphView::transitions
    float elapsed;
    float duration;
    int32_t ease;
    ages_asset_id profile;   // blend profile, 0 = none
};
static_assert(sizeof(ActiveTransition) == 32, "state layout");

struct MachineState {
    uint32_t active;         // relative to the machine's first state
    uint32_t initialized;    // 0: enter the entry state on the next update
    float time_in_state;
    uint32_t count;          // live transitions, oldest first
    ActiveTransition running[AGES_ANIMGRAPH_MAX_ACTIVE_TRANSITIONS];
};
static_assert(sizeof(MachineState) == 16 + 32 * AGES_ANIMGRAPH_MAX_ACTIVE_TRANSITIONS, "state layout");

struct Instance {
    ages_asset_id graph;
    uint64_t user_data;
    uint32_t curve_count;
    uint32_t _pad0;
    uint32_t* curve_ids;        // [curve_count]
    float* curves;              // [curve_count]: last output, read by CURVE rules
    float* params;              // [param_count]
    NodeState* nodes;           // [node_count]
    float* node_floats;         // [GraphRuntime::float_count]
    BlendSpaceState* spaces;    // [GraphRuntime::space_count]
    MachineState* machines;     // [machine_count]
    SyncGroup sync[AGES_ANIMGRAPH_MAX_SYNC_GROUPS];
    MontageSet montages;
};

struct Context {
    Host host;
    anim::Space space;
    anim::Registry registry;
    anim::Scratch scratch;       // grown by reserve_scratch as instances appear
    HandlePool pool;
    Array<Instance*> instances;  // by slot index, null when free
};

inline Instance* find_instance(Context& c, uint64_t id)
{
    if (!c.pool.valid(id)) return nullptr;
    return c.instances[HandlePool::index(id)];
}

// The runtime of a registered graph, or null.
inline const GraphRuntime* graph_runtime(const Context& c, ages_asset_id graph)
{
    const anim::Asset* a = c.registry.find(graph);
    if (!a || a->magic != AGES_ASSET_ANIM_GRAPH) return nullptr;
    return static_cast<const GraphRuntime*>(c.registry.attachment(graph));
}

// graph_cook.cpp: the registry validator (user = Context*) and the runtime.
ages_result graph_register_check(void* user, const anim::Registry& registry, const void* blob,
                                 uint64_t size);
bool graph_prepare(Context& c, ages_asset_id graph);

// evaluate.cpp. MAIN: grows the per-worker scratch for one instance.
bool reserve_scratch(Context& c, const GraphRuntime& g, uint32_t curve_count);

// instance.cpp
// A zeroed instance with its arrays sized for the graph; null if out of memory.
Instance* instance_alloc(Context& c, const GraphRuntime& g, uint32_t curve_count);
void instance_free(Context& c, Instance* instance);
void destroy_instances(Context& c);  // all of them, and reset the handle pool
// Instances that use the asset (as their graph or as a playing montage).
uint32_t instance_uses(const Context& c, ages_asset_id asset);

}  // namespace animgraph
}  // namespace ages

#endif
