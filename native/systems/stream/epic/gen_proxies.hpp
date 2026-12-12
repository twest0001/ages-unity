// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/WorldPartition/RuntimeHashSet/WorldPartitionRuntimeHashSetHLODGeneration.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Proxy cells: one proxy per (source cell, proxy layer), placed by the source
// cell's content in the layer's grid and carrying the source's layer set. The
// proxies of one level are the sources of the next, up the layers' parents.
// Always-loaded cells need no proxy.
//
// Changes from the original:
//  - proxies are records (source cell, layer, proxy cell); nothing is built or
//    saved here, the engine bakes the meshes;
//  - levels are processed grid by grid in dependency order instead of repeated
//    generation passes, so a proxy cell's content is complete before it is a
//    source; a cycle between the grids of spatial layers and their spatial
//    parents is refused. Proxies of non-spatial layers are built last.
#ifndef AGES_STREAM_EPIC_GEN_PROXIES_HPP
#define AGES_STREAM_EPIC_GEN_PROXIES_HPP

#include "epic/gen_cells.hpp"

namespace ages {
namespace stream {

struct ProxyLayer {
    uint32_t grid;
    uint32_t parent;  // or AGES_STREAM_NONE
    bool spatial;
};

struct ProxyRequest {
    uint32_t source_cell;
    uint32_t layer;
};

struct Proxy {
    uint32_t source_cell;
    uint32_t layer;
    uint32_t proxy_cell;
};

// `requests`: the (cell, layer) pairs of the content cells, duplicates allowed;
// always-loaded cells are skipped. Adds proxy cells to `cells`. grid_count <= 64.
// AGES_ERR_INVALID_ARG: spatial proxy grids depend on each other in a cycle, or
// content doesn't fit a proxy grid.
ages_result build_proxies(const Host& host, const GridSetup* grids, uint32_t grid_count, const ProxyLayer* layers,
                          uint32_t layer_count, const Array<ProxyRequest>& requests, CellTable* cells, Array<Proxy>* out);

}  // namespace stream
}  // namespace ages

#endif
