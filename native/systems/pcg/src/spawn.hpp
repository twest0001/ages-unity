// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Owned instance data of one spawn batch, shared by the task that made it, the
// result cache and the cell's published batches (refs: MAIN only).
#ifndef AGES_PCG_SPAWN_HPP
#define AGES_PCG_SPAWN_HPP

#include "src/util.hpp"

namespace ages {
namespace pcg {

struct SpawnBlock {
    ages::Host host;
    uint32_t refs = 1;
    uint32_t entry_index = 0;
    uint32_t sub_index = 0;
    uint32_t flags = 0;  // AGES_PCG_BATCH_*
    uint64_t asset_id = 0;
    int32_t kind = 0;
    uint32_t custom_float_count = 0;
    ages_pcg_dbox bounds;
    ages::Array<ages_pcg_dtransform> transforms;
    ages::Array<float> custom;
    ages::Array<int32_t> seeds;

    explicit SpawnBlock(ages::Host h) : host(h), bounds(empty_box()), transforms(h), custom(h), seeds(h) {}
    uint32_t count() const { return transforms.size(); }
    uint64_t content_hash() const;
    uint64_t memory_bytes() const;
};

inline void spawn_retain(SpawnBlock* b) { ++b->refs; }
inline void spawn_release(SpawnBlock* b)
{
    if (b && --b->refs == 0) {
        const ages::Host host = b->host;
        host.destroy(b);
    }
}

}  // namespace pcg
}  // namespace ages

#endif
