// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The AGRF blob and the one set of rules a graph must obey. The cooker runs
// graph_validate on the host's description and register runs it on the blob, so
// the evaluator may trust every index it finds in a registered graph.
#ifndef AGES_ANIMGRAPH_GRAPH_BLOB_HPP
#define AGES_ANIMGRAPH_GRAPH_BLOB_HPP

#include <stdint.h>

#include "ages/ages_animgraph.h"
#include "ages/core/host.hpp"

namespace ages {
namespace animgraph {

// The graph as flat arrays: into a desc while cooking, into the blob once
// registered. In a blob, ages_ag_node.asset and ages_ag_transition.blend_profile
// hold content hashes, not ids.
struct GraphView {
    uint64_t skeleton_hash;
    uint32_t bone_count;
    uint32_t param_count, node_count, input_count, machine_count, state_count;
    uint32_t transition_count, condition_count, bone_filter_count, int_count, float_count;
    const ages_ag_param* params;
    const ages_ag_node* nodes;
    const int32_t* inputs;
    const ages_ag_machine* machines;
    const ages_ag_state* states;
    const ages_ag_transition* transitions;
    const ages_ag_condition* conditions;
    const ages_ag_bone_filter* bone_filters;
    const int32_t* ints;
    const float* floats;
};

// Collects problems; `out` may be null (register only needs to know there are none).
struct Diagnostics {
    ages_ag_diagnostic* out;
    uint32_t capacity;
    uint32_t count;
    uint32_t errors;

    void add(int32_t severity, int32_t node, int32_t machine, int32_t state, int32_t transition,
             const char* message);
    void node_error(uint32_t node, const char* message)
    {
        add(AGES_AG_DIAG_ERROR, int32_t(node), -1, -1, -1, message);
    }
    void graph_error(const char* message) { add(AGES_AG_DIAG_ERROR, -1, -1, -1, -1, message); }
};

// Structure only: indices, counts, ranges, ordering, finite values. Asset
// references are checked by the caller. view.bone_count must be set.
void graph_validate(const GraphView& view, Diagnostics& diags);

// Checks the header and the array bounds of an untrusted blob (not the rules).
ages_result graph_open(const void* blob, uint64_t size, GraphView* out);

// Writes the AGRF blob of a validated view (assets already content hashes).
ages_result graph_encode(Host host, const GraphView& view, const ages_writer* out);

// The asset kind a node's `asset` must be (0 = it must have none). *optional is
// set when 0 is also allowed.
uint32_t node_asset_kind(int32_t node_kind, bool* optional);

}  // namespace animgraph
}  // namespace ages

#endif
