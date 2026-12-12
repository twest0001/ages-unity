// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// What OpContext::runtime and OpCreate::runtime point at: one per node of an instance.
// It records the buffers the node holds, so the runtime can carry the use counts
// across state_load and live updates and release them when the instance is destroyed.
// An op only ever sees it as an opaque pointer.
#ifndef AGES_AG_NODE_RUNTIME_HPP
#define AGES_AG_NODE_RUNTIME_HPP

#include "src/buffers.hpp"

namespace ages {
namespace ag {

// Uses one node can hold at once (nodes with buffer inputs; others hold none).
constexpr uint32_t kNodeBufferHolds = 4;

struct NodeRuntime {
    BufferRegistry* buffers;
    const char* strings;     // the graph's string table
    uint32_t string_bytes;
    uint32_t hold_capacity;  // 0 or kNodeBufferHolds
    uint64_t* holds;         // buffer ids held; 0 = free entry
};

// Release every buffer the node still holds.
void node_release_holds(NodeRuntime& node);

} // namespace ag
} // namespace ages

#endif
