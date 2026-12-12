// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/WorldPartition/RuntimeHashSet/WorldPartitionRuntimeHashSetHLODGeneration.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// See gen_proxies.hpp for the list of changes.
#include "epic/gen_proxies.hpp"

#include <algorithm>

namespace ages {
namespace stream {

namespace {

constexpr uint32_t kMaxGrids = 64;
constexpr uint32_t kMaxProxies = 1u << 24;

bool request_less(const ProxyRequest& a, const ProxyRequest& b)
{
    return a.source_cell != b.source_cell ? a.source_cell < b.source_cell : a.layer < b.layer;
}

// One proxy per distinct request in `queue`, which is sorted in place.
ages_result emit_proxies(const GridSetup* grids, const ProxyLayer* layers, Array<ProxyRequest>& queue,
                         CellTable* cells, Array<Proxy>* out)
{
    std::sort(queue.begin(), queue.end(), request_less);
    for (uint32_t i = 0; i < queue.size(); ++i) {
        const ProxyRequest r = queue[i];
        if (i && queue[i - 1].source_cell == r.source_cell && queue[i - 1].layer == r.layer) continue;
        const Cell source = (*cells)[r.source_cell];  // a copy: add() may move the cells
        const uint32_t grid = layers[r.layer].grid;
        const CellContent content = {grid, source.set, source.priority, layers[r.layer].spatial,
                                     false, false, source.content};
        GridPlacement place;
        uint32_t proxy_cell;
        if (!place_content(grids[grid], content, &place)) return AGES_ERR_INVALID_ARG;
        if (!cells->add(grids[grid], content, place, &proxy_cell)) return AGES_ERR_OUT_OF_MEMORY;
        if (out->size() >= kMaxProxies) return AGES_ERR_INVALID_ARG;
        if (!out->push(Proxy{r.source_cell, r.layer, proxy_cell})) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

}  // namespace

ages_result build_proxies(const Host& host, const GridSetup* grids, uint32_t grid_count, const ProxyLayer* layers,
                          uint32_t layer_count, const Array<ProxyRequest>& requests, CellTable* cells, Array<Proxy>* out)
{
    // Order the grids so that a layer's grid comes before its parent's. Only a
    // spatial layer with a spatial parent makes an order: proxies of non-spatial
    // layers go into always-loaded cells, which feed nothing, so they are built last.
    uint64_t incoming[kMaxGrids] = {};  // bit i: grid i feeds this one
    for (uint32_t l = 0; l < layer_count; ++l) {
        const uint32_t parent = layers[l].parent;
        if (parent != AGES_STREAM_NONE && layers[l].spatial && layers[parent].spatial)
            incoming[layers[parent].grid] |= 1ull << layers[l].grid;
    }

    Array<ProxyRequest> pending[kMaxGrids];  // spatial layers, per grid
    Array<ProxyRequest> last(host, AGES_MEM_TEMP);
    for (uint32_t g = 0; g < grid_count; ++g) pending[g].init(host, AGES_MEM_TEMP);
    auto queue = [&](const ProxyRequest& r) {
        return layers[r.layer].spatial ? pending[layers[r.layer].grid].push(r) : last.push(r);
    };
    for (const ProxyRequest& r : requests)
        if (((*cells)[r.source_cell].flags & AGES_STREAM_CELL_SPATIAL) && !queue(r)) return AGES_ERR_OUT_OF_MEMORY;

    uint64_t done = 0;
    for (uint32_t n = 0; n < grid_count; ++n) {
        uint32_t g = 0;
        while (g < grid_count && ((done >> g) & 1 || (incoming[g] & ~done))) ++g;
        if (g == grid_count) return AGES_ERR_INVALID_ARG;  // cycle
        done |= 1ull << g;

        const uint32_t first = out->size();
        const ages_result r = emit_proxies(grids, layers, pending[g], cells, out);
        if (r != AGES_OK) return r;
        // This grid's cells are complete: its spatial proxy cells feed the parents.
        for (uint32_t i = first; i < out->size(); ++i) {
            const Proxy p = (*out)[i];
            const uint32_t parent = layers[p.layer].parent;
            if (parent == AGES_STREAM_NONE || !((*cells)[p.proxy_cell].flags & AGES_STREAM_CELL_SPATIAL)) continue;
            if (!queue(ProxyRequest{p.proxy_cell, parent})) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    return emit_proxies(grids, layers, last, cells, out);
}

}  // namespace stream
}  // namespace ages
