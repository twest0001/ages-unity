// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Track A internal: cooking, serialising and owning lane graphs.
#ifndef AGES_CROWD_GRAPH_H
#define AGES_CROWD_GRAPH_H

#include "../crowd_internal.h"

namespace ages {
namespace crowd {

inline void graph_init(Graph& g, const Host& host)
{
    g.zones.init(host, AGES_MEM_ASSET);
    g.lanes.init(host, AGES_MEM_ASSET);
    g.points.init(host, AGES_MEM_ASSET);
    g.links.init(host, AGES_MEM_ASSET);
    g.grid_start.init(host, AGES_MEM_ASSET);
    g.grid_items.init(host, AGES_MEM_ASSET);
}

// Cooks a validated-or-not description into `out` (already graph_init'ed).
// Failures are logged with the offending element. (epic/graph/build.cpp)
ages_result graph_build_from_desc(const Host& host, const Frame& frame, const ages_crowd_graph_desc& desc, Graph& out);

// src/graph/blob.cpp
ages_result graph_write(const Host& host, const Graph& g, const ages_writer* out);
// Validates every count, range and float; the blob is untrusted.
ages_result graph_read(const void* blob, uint64_t size, Graph& out);

}  // namespace crowd
}  // namespace ages

#endif
