// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The plugin context (one per loaded image).
#ifndef AGES_AG_CONTEXT_HPP
#define AGES_AG_CONTEXT_HPP

#include "ages/ages_plugin.h"
#include "ages/core/handle_pool.hpp"
#include "ages/core/hash_map.hpp"
#include "src/buffers.hpp"
#include "src/catalog.hpp"
#include "src/instance.hpp"

namespace ages {
namespace ag {

struct GraphEntry {
    uint64_t id;
    Plan* plan;         // null: free entry
    uint32_t instances; // live instances
    uint32_t _pad0;
};

} // namespace ag
} // namespace ages

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(ages::Host h) : host(h), graphs(h), graph_ids(h), handles(h, AGES_AG_MAX_INSTANCES) {}

    ages::Host host;
    ages::ag::CatalogIndex catalog;
    ages::ag::BufferRegistry buffers;
    ages::Array<ages::ag::GraphEntry> graphs;
    ages::HashMap64 graph_ids; // graph id -> index into graphs
    ages::HandlePool handles;
    ages::ag::InstanceSlot* instances = nullptr; // [AGES_AG_MAX_INSTANCES], never moves
};

#endif
