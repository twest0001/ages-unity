// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/spawn.hpp"

namespace ages {
namespace pcg {

uint64_t SpawnBlock::content_hash() const
{
    Hasher h;
    h.u32(custom_float_count);
    h.u64(asset_id);
    h.i32(kind);
    h.bytes(transforms.data(), uint64_t(transforms.size()) * sizeof(ages_pcg_dtransform));
    h.bytes(custom.data(), uint64_t(custom.size()) * sizeof(float));
    h.bytes(seeds.data(), uint64_t(seeds.size()) * sizeof(int32_t));
    return h.value();
}

uint64_t SpawnBlock::memory_bytes() const
{
    return sizeof(*this) + uint64_t(transforms.capacity()) * sizeof(ages_pcg_dtransform) +
           uint64_t(custom.capacity()) * sizeof(float) + uint64_t(seeds.capacity()) * sizeof(int32_t);
}

bool SpawnSink::add_batch(const SpawnInstances& in)
{
    if (in.count == 0) return true;
    if (!in.transforms || in.custom_float_count > AGES_PCG_MAX_CUSTOM_FLOATS ||
        (in.custom_float_count && !in.custom))
        return false;
    // Two passes: ordinary instances, then mirrored ones (reverse culling).
    for (uint32_t pass = 0; pass < 2; ++pass) {
        SpawnBlock* block = nullptr;
        for (uint32_t i = 0; i < in.count; ++i) {
            const dvec3 s = in.transforms[i].scale;
            const uint32_t mirrored = s.x * s.y * s.z < 0.0 ? 1u : 0u;
            if (mirrored != pass) continue;
            if (!block) {
                const uint32_t flags = pass ? AGES_PCG_BATCH_REVERSE_CULLING : 0;
                for (SpawnBlock* b : blocks) {
                    if (b->entry_index == in.entry_index && b->sub_index == in.sub_index && b->flags == flags &&
                        b->kind == in.kind && b->asset_id == in.asset_id &&
                        b->custom_float_count == in.custom_float_count) {
                        block = b;
                        break;
                    }
                }
                if (!block) {
                    block = host.create<SpawnBlock>(host);
                    if (!block) return false;
                    block->entry_index = in.entry_index;
                    block->sub_index = in.sub_index;
                    block->flags = flags;
                    block->asset_id = in.asset_id;
                    block->kind = in.kind;
                    block->custom_float_count = in.custom_float_count;
                    if (!blocks.push(block)) {
                        spawn_release(block);
                        return false;
                    }
                }
            }
            if (!block->transforms.push(in.transforms[i])) return false;
            if (!block->seeds.push(in.seeds ? in.seeds[i] : 0)) return false;
            if (in.custom_float_count &&
                !block->custom.append(in.custom + size_t(i) * in.custom_float_count, in.custom_float_count))
                return false;
            const dbox local = box_is_empty(in.local_bounds) ? dbox{{0, 0, 0}, {0, 0, 0}} : in.local_bounds;
            block->bounds = box_union(block->bounds, transform_box(in.transforms[i], local));
        }
    }
    return true;
}

}  // namespace pcg
}  // namespace ages
