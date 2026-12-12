// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Internal contract of the dialog system (docs/systems/dialog/DESIGN.md): the
// live-state structures and who implements what. Lead-owned: tracks A and C
// build against it; send the lead a diff to change it.
//
//   src/dialog_asset.cpp   (A) asset_parse
//   src/dialog_plugin.cpp  (A) descriptor, table, serial checks, asset registry,
//                              world_* helpers, state_save/state_load forwarding
//   epic/dialog_flow.cpp   (A) flow_* : the ported traversal (EULA only)
//   src/dialog_state.cpp   (C) world_state_save / world_state_load
//
// Everything below is plain data with explicit padding and no pointers inside an
// Instance, so state can be written field by field.

#pragma once

#include <stdint.h>

#include "ages/ages_dialog.h"
#include "ages/core/array.hpp"
#include "ages/core/handle_pool.hpp"
#include "ages/core/host.hpp"
#include "ages/core/rng.hpp"

namespace ages {
namespace dialog {

// A node anywhere in the registry. node_id 0 = none.
struct NodeRef {
    uint64_t asset_id;
    uint32_t node_id;
    uint32_t _pad0;
};

inline bool operator==(const NodeRef& a, const NodeRef& b)
{
    return a.asset_id == b.asset_id && a.node_id == b.node_id;
}

// Where to continue when a linked sub-conversation dead-ends; top is last.
struct ScopeStack {
    uint32_t count;
    uint32_t _pad0;
    NodeRef items[AGES_DIALOG_MAX_SCOPE];
};

// One way forward from the current node.
struct Branch {
    NodeRef node;          // destination
    uint32_t choice_def;   // in node.asset_id's table; AGES_DIALOG_NONE: followed silently
    uint32_t param;        // repeat index
    int32_t result;        // AGES_DIALOG_REQ_* when it was offered
    uint32_t return_count; // pushed onto the scope stack when taken
    NodeRef returns[AGES_DIALOG_MAX_LINK_DEPTH];
};

// What "return to last / current choice" restores.
struct Checkpoint {
    Branch branch;    // the node that paused, as it was reached
    ScopeStack scope; // after branch.returns were pushed
};

struct Instance {
    uint64_t asset_id; // start asset: entry points and variables
    uint64_t user;
    int32_t status;     // AGES_DIALOG_STATUS_*
    int32_t end_reason; // AGES_DIALOG_END_*
    uint32_t serial;    // bumped every time it starts waiting or the choices change
    uint32_t entry_id;
    uint32_t rng[4]; // ages::Rng state
    uint32_t branch_count;
    uint32_t checkpoint_count;
    uint32_t var_count;
    uint32_t _pad0;
    Branch current; // current.node.node_id == 0: none
    Branch start;   // for RETURN_START
    ScopeStack scope;
    Branch branches[AGES_DIALOG_MAX_CHOICES];
    Checkpoint checkpoints[AGES_DIALOG_MAX_CHECKPOINTS]; // oldest first
    uint32_t var_names[AGES_DIALOG_MAX_VARS];
    int32_t var_types[AGES_DIALOG_MAX_VARS]; // AGES_DIALOG_TYPE_*
    uint32_t vars[AGES_DIALOG_MAX_VARS];
};

// A validated blob; every pointer points into it.
struct AssetView {
    const ages_dialog_asset_header* header;
    const ages_dialog_node_def* nodes;
    const uint32_t* links;
    const ages_dialog_requirement_def* requirements;
    const ages_dialog_effect_def* effects;
    const ages_dialog_choice_def* choices;
    const ages_dialog_var_def* vars;
    const ages_dialog_entry_def* entries;
};

struct Asset {
    uint64_t asset_id;
    uint8_t* bytes; // host memory, owned by the world
    uint32_t size;
    uint32_t _pad0;
    AssetView view;
};

// Everything a context owns. The plugin file defines
// `struct ages_plugin_ctx { ages::dialog::World world; };`.
struct World {
    Host host;
    Array<Asset> assets;     // ascending asset_id
    HandlePool instances;    // ids of ages_dialog_instance
    Array<Instance*> slots;  // by HandlePool::index; null when free
};

// ---- lookups ---------------------------------------------------------------
inline const Asset* find_asset(const World& world, uint64_t asset_id)
{
    uint32_t lo = 0, hi = world.assets.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (world.assets[mid].asset_id < asset_id) lo = mid + 1;
        else hi = mid;
    }
    return lo < world.assets.size() && world.assets[lo].asset_id == asset_id ? &world.assets[lo] : nullptr;
}

inline const ages_dialog_node_def* find_node(const AssetView& view, uint32_t node_id)
{
    uint32_t lo = 0, hi = view.header->node_count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (view.nodes[mid].id < node_id) lo = mid + 1;
        else hi = mid;
    }
    return lo < view.header->node_count && view.nodes[lo].id == node_id ? &view.nodes[lo] : nullptr;
}

// The instance slot of variable `index` of `view` (matched by name), or -1.
inline int32_t var_slot(const Instance& inst, const AssetView& view, uint32_t index)
{
    if (index >= view.header->var_count) return -1;
    const uint32_t name = view.vars[index].name_id;
    for (uint32_t i = 0; i < inst.var_count; ++i)
        if (inst.var_names[i] == name) return int32_t(i);
    return -1;
}

// ---- dialog_asset.cpp ------------------------------------------------------
// Validates an untrusted, 4-byte aligned blob. On failure returns
// AGES_ERR_CORRUPT_DATA or AGES_ERR_VERSION and sets *why to a static string.
ages_result asset_parse(const void* data, uint64_t size, AssetView* out, const char** why);

// ---- dialog_plugin.cpp -----------------------------------------------------
// A zeroed instance on host memory (AGES_MEM_STATE), or null.
Instance* instance_alloc(World& world);
// Frees every instance and empties the pool; assets stay.
void clear_instances(World& world);

// ---- dialog_state.cpp ------------------------------------------------------
ages_result world_state_save(const World& world, const ages_writer* out);
// `world` has assets registered and no instances. On failure it must still have none.
ages_result world_state_load(World& world, const void* blob, uint64_t size);

// ---- epic/dialog_flow.cpp --------------------------------------------------
struct CmdWriter {
    ages_dialog_cmd* out;
    uint32_t capacity; // >= AGES_DIALOG_MAX_CMDS, checked by the caller
    uint32_t count;
};

// One call into the traversal for one instance.
struct Flow {
    const World* world;
    Instance* inst;
    ages_dialog_instance id;
    CmdWriter cmds;
    uint32_t steps; // nodes entered by this call, for AGES_DIALOG_MAX_STEPS
};

// The caller has checked status and serial; flow_choose and flow_complete return
// an error, changing nothing, for a bad index or result.
void flow_start(Flow& flow, uint32_t entry_id, uint32_t identifier_id);
ages_result flow_choose(Flow& flow, uint32_t choice_index);
ages_result flow_complete(Flow& flow, const ages_dialog_result& result);
void flow_refresh(Flow& flow);
void flow_end(Flow& flow, int32_t end_reason);
// Writes up to `capacity` choices (out may be null when capacity is 0) and
// returns how many there are; 0 unless WAITING_CHOICE.
uint32_t flow_choices(const World& world, const Instance& inst, ages_dialog_choice* out, uint32_t capacity);

}  // namespace dialog
}  // namespace ages
