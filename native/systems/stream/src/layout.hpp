// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cooked layouts.
//
// The "AGSL" blob, version 1 (AGES_STREAM_LAYOUT_VERSION). Little-endian, no
// pointers, every section starts on an 8-byte offset:
//
//   header (48 bytes)
//     u32 magic              AGES_STREAM_LAYOUT_MAGIC
//     u32 version            AGES_STREAM_LAYOUT_VERSION
//     u64 total_size         bytes of the whole blob
//     u64 hash               layout_hash() of the blob with this field zero
//     u32 grid_count, layer_count, layer_index_count, cell_count, proxy_count
//     u32 flags              AGES_STREAM_LAYOUT_*
//   ages_stream_grid_desc   [grid_count]          40 bytes each
//   ages_stream_layer_desc  [layer_count]         16 bytes each
//   uint32_t                [layer_index_count]   padded to 8 bytes
//   ages_stream_cell_desc   [cell_count]          104 bytes each
//   ages_stream_proxy_desc  [proxy_count]         24 bytes each
//
// The hash is over the content, so it also detects corruption. A blob is
// untrusted: layout_register checks the sizes and the hash, then every index and
// value, with the same validator layout_cook uses.
#ifndef AGES_STREAM_LAYOUT_HPP
#define AGES_STREAM_LAYOUT_HPP

#include "ages/ages_stream.h"
#include "ages/core/array.hpp"
#include "ages/core/hash_map.hpp"
#include "epic/static_rtree.hpp"
#include "src/space.hpp"

namespace ages {
namespace stream {

constexpr uint32_t kMaxGrids = 64;
constexpr uint32_t kMaxLayers = 65535;
constexpr uint32_t kMaxCells = 1u << 24;
constexpr uint32_t kMaxProxies = 1u << 24;
constexpr uint32_t kMaxLayerIndices = 1u << 26;

struct LayoutHeader {
    uint32_t magic, version;
    uint64_t total_size, hash;
    uint32_t grid_count, layer_count, layer_index_count, cell_count, proxy_count, flags;
};
static_assert(sizeof(LayoutHeader) == 48, "AGSL header");

// The arrays of a layout, wherever they live.
struct LayoutArrays {
    const ages_stream_grid_desc* grids;
    const ages_stream_layer_desc* layers;
    const uint32_t* layer_indices;
    const ages_stream_cell_desc* cells;
    const ages_stream_proxy_desc* proxies;
    uint32_t grid_count, layer_count, layer_index_count, cell_count, proxy_count, flags;
};

// What the per-frame tests read, in ground coordinates (u, v, h).
struct CellGeom {
    float min[3], max[3];                  // streaming bounds
    float content_min[3], content_max[3];  // content bounds
    uint32_t grid;
    uint32_t flags;  // AGES_STREAM_CELL_*
};

// Per cell: a CSR list of proxy indices.
struct ProxyLists {
    Array<uint32_t> first;  // cell_count + 1
    Array<uint32_t> items;
};

struct Layout {
    uint64_t asset_id = 0;
    uint64_t hash = 0;
    uint32_t flags = 0;
    uint32_t users = 0;  // worlds on this layout
    uint32_t grid_count = 0;

    Array<ages_stream_grid_desc> grids;
    Array<ages_stream_layer_desc> layers;
    Array<uint32_t> layer_parents;
    Array<uint32_t> layer_order;  // parents before children
    Array<uint32_t> layer_indices;
    Array<ages_stream_cell_desc> cells;
    Array<ages_stream_proxy_desc> proxies;

    // Derived at register time.
    Array<CellGeom> geom;
    Array<int64_t> priority;  // cell priority + its layers' priorities
    Array<uint32_t> always_loaded;
    HashMap64 key_to_cell;
    ProxyLists by_source;  // proxies standing in for a cell
    ProxyLists by_host;    // proxies living in a cell
    StaticRTree<2> flat[kMaxGrids];  // 2D cells of each grid
    StaticRTree<3> solid[kMaxGrids]; // 3D cells of each grid
};

uint64_t layout_hash(const void* blob, uint64_t size);

// AGES_OK, AGES_ERR_CORRUPT_DATA or AGES_ERR_OUT_OF_MEMORY; logs the reason.
ages_result validate_layout(Host host, const LayoutArrays& a);

ages_result cook_layout(Host host, const ages_stream_layout_desc* desc, const ages_writer* out);

// Builds a Layout from an untrusted blob.
ages_result load_layout(Host host, const Space& space, const void* blob, uint64_t blob_size, Layout** out);

}  // namespace stream
}  // namespace ages

#endif
