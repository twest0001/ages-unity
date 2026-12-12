// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A registered collection: the library's own validated copy of a cooked blob
// (layout: destruct_asset_format.h) and views into it.
#ifndef AGES_DESTRUCT_ASSET_HPP
#define AGES_DESTRUCT_ASSET_HPP

#include "ages/core/array.hpp"
#include "ages/epic/ages_destruct_epic.h"
#include "destruct_asset_format.h"

namespace ages::destruct {

struct AssetData {
    Array<uint64_t> storage;          // the blob, 8-byte aligned
    epic::Asset view{};               // points into storage
    uint32_t hull_point_count = 0;
    const uint32_t* part_counts = nullptr; // the parts section (points per part), or null
    Array<uint32_t> part_first;       // per node: its first entry in part_counts (nodes with >= 2 parts)
    uint32_t leaf_count = 0;
    uint32_t level_count = 0;
    float meters_per_unit = 1.0f;
    uint64_t content_hash = 0;
    uint32_t users = 0;               // objects made from it
};

// Copies the untrusted blob into `out` and validates all of it. Returns
// AGES_ERR_CORRUPT_DATA, AGES_ERR_VERSION, AGES_ERR_UNSUPPORTED (cooked for other
// units) or AGES_ERR_OUT_OF_MEMORY; `out` is not usable after a failure.
ages_result load_asset(Host host, const void* blob, uint64_t blob_size, AssetData* out);

void fill_asset_info(const AssetData& asset, ages_destruct_asset_info* out);

} // namespace ages::destruct

#endif
