// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: Engine/Plugins/Mutable/Source/MutableRuntime/Private/MuR/OpLayoutRemoveBlocks.h, OpLayoutPack.cpp, Layout.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include "../internal/kernel_util.hpp"

namespace ages {
namespace custom {
namespace {

/* EPackStrategy and EReductionMethod. */
constexpr uint32_t PACK_RESIZEABLE = 0, PACK_FIXED = 1, REDUCE_UNITARY = 1;
constexpr int32_t MAX_PACK_WIDTH = 256; /* width of the horizon */

struct PackBlock {
    int32_t index;
    int32_t size[2];
    int32_t priority;
    bool reduce_both, reduce_by_two;
};

struct PackScratch {
    TArray<int32_t> sizes;      /* 2 per source block */
    TArray<int32_t> positions;  /* 2 per source block */
    TArray<int32_t> reductions; /* 2 per source block */
    TArray<PackBlock> sorted;
};

bool compare_blocks(const PackBlock& a, const PackBlock& b)
{
    if (a.size[1] != b.size[1]) return a.size[1] > b.size[1];
    const int64_t area_a = int64_t(a.size[0]) * a.size[1], area_b = int64_t(b.size[0]) * b.size[1];
    if (area_a != area_b) return area_a > area_b;
    return a.index < b.index;
}

bool compare_blocks_priority(const PackBlock& a, const PackBlock& b)
{
    return a.priority == b.priority ? compare_blocks(a, b) : a.priority > b.priority;
}

/* Both orders are total, so any sort gives UE's result. */
void sort_blocks(TArray<PackBlock>& blocks, bool (*less)(const PackBlock&, const PackBlock&))
{
    for (int32 i = 1; i < blocks.Num(); ++i) {
        const PackBlock block = blocks[i];
        int32 at = i;
        for (; at > 0 && less(block, blocks[at - 1]); --at) blocks[at] = blocks[at - 1];
        blocks[at] = block;
    }
}

int32_t round_up_pow2(int32_t value)
{
    int32_t result = 1;
    while (result < value && result < (1 << 30)) result <<= 1;
    return result;
}

void reduction_operation(int32_t& size, uint32_t method, bool by_two)
{
    if (method == REDUCE_UNITARY) size -= (by_two && size > 2) ? 2 : 1;
    else size /= 2;
}

/* Reduces one side of the block at `iterator`, updating the area and the iterator. */
void reduce_block(PackScratch& scratch, int64_t& area, int32& iterator, uint32_t method)
{
    PackBlock& block = scratch.sorted[iterator];
    int32_t* size = &scratch.sizes[block.index * 2];
    int32_t* reductions = &scratch.reductions[block.index * 2];
    const int64_t old_area = int64_t(block.size[0]) * block.size[1];
    bool pass = false;
    auto reduce = [&](int axis) {
        reduction_operation(block.size[axis], method, block.reduce_by_two);
        reduction_operation(size[axis], method, block.reduce_by_two);
        pass = true;
    };
    if (old_area > 0 && (block.size[0] != 1 || block.size[1] != 1)) {
        if (block.reduce_both) {
            for (int axis = 0; axis < 2; ++axis)
                if (block.size[axis] > 1) reduce(axis);
        } else {
            int axis;
            if (reductions[0] > reductions[1]) axis = 1;
            else if (reductions[0] < reductions[1]) axis = 0;
            else {
                axis = iterator % 2;
                if (block.size[axis] <= 1) axis = iterator == 0 ? 1 : 0;
            }
            if (block.size[axis] > 1) reduce(axis);
            reductions[axis] += 1;
        }
    } else {
        pass = true;
    }
    area -= old_area - int64_t(block.size[0]) * block.size[1];
    if (pass && ++iterator >= scratch.sorted.Num()) iterator = 0;
}

bool any_reducible(const PackScratch& scratch)
{
    for (const PackBlock& b : scratch.sorted)
        if (b.size[0] > 0 && b.size[1] > 0 && (b.size[0] > 1 || b.size[1] > 1)) return true;
    return false;
}

/* Places the sorted blocks on a horizon max_x wide. False when a fixed layout
 * does not fit in layout_y rows. */
bool set_positions(PackScratch& scratch, int32_t best_y, int32_t layout_y, int32_t max_x, int32_t& max_y,
                   uint32_t strategy)
{
    const int32 count = scratch.sorted.Num();
    TArray<uint8> packed_flag;
    packed_flag.SetNumZeroed(count);
    int32_t horizon[MAX_PACK_WIDTH] = {};
    max_y = 0;
    bool fits = true;
    int32 packed = 0;
    while (packed < count) {
        int32 best = -1, best_x = -1, best_level = -1;
        int32 holed = -1, holed_x = -1, holed_level = -1;
        for (int32 candidate = 0; candidate < count; ++candidate) {
            if (packed_flag[candidate]) continue;
            const int32_t size_x = scratch.sorted[candidate].size[0], size_y = scratch.sorted[candidate].size[1];
            int32_t min_x = INT32_MAX, min_y = INT32_MAX; /* smallest other unpacked block */
            for (int32 b = 0; b < count; ++b) {
                if (packed_flag[b] || b == candidate) continue;
                if (scratch.sorted[b].size[0] < min_x) min_x = scratch.sorted[b].size[0];
                if (scratch.sorted[b].size[1] < min_y) min_y = scratch.sorted[b].size[1];
            }
            int32_t level_here = INT32_MAX, x_here = 0;
            int32_t level_solid = INT32_MAX, x_solid = 0; /* without leaving a hole */
            for (int32_t x = 0; x <= max_x - size_x; ++x) {
                int32_t level = 0;
                for (int32_t xs = x; xs < x + size_x; ++xs)
                    if (horizon[xs] > level) level = horizon[xs];
                if (level < level_here) {
                    level_here = level;
                    x_here = x;
                }
                bool hole = (min_y != INT32_MAX && int64_t(level_here) + size_y < best_y &&
                             int64_t(level_here) + min_y + size_y > best_y) ||
                            (min_x != INT32_MAX && x_here + size_x < max_x && x_here + min_x + size_x > max_x);
                for (int32_t xs = x; !hole && xs < x + size_x; ++xs) hole = level > horizon[xs];
                if (!hole && level < level_solid) {
                    level_solid = level;
                    x_solid = x;
                }
            }
            if (level_solid <= level_here) {
                best = candidate;
                best_x = x_solid;
                best_level = level_solid;
                break;
            }
            if (holed < 0) {
                holed = candidate;
                holed_x = x_here;
                holed_level = level_here;
            }
        }
        if (best < 0) {
            best = holed;
            best_x = holed_x;
            best_level = holed_level;
        }
        if (best < 0 || best_x < 0) return false;
        const PackBlock& block = scratch.sorted[best];
        for (int32_t xs = best_x; xs < best_x + block.size[0]; ++xs) horizon[xs] = best_level + block.size[1];
        scratch.positions[block.index * 2] = best_x;
        scratch.positions[block.index * 2 + 1] = best_level;
        if (best_level + block.size[1] > max_y) max_y = best_level + block.size[1];
        if (strategy == PACK_FIXED && max_y > layout_y) {
            fits = false;
            break;
        }
        packed_flag[best] = 1;
        ++packed;
    }
    if (packed < count) fits = false;
    max_y = round_up_pow2(max_y);
    return fits;
}

} // namespace

/* UE LayoutPack3. Differences: a layout wider than the horizon, a block over
 * 256 cells and a fixed layout that cannot be reduced any further are errors
 * here; UE asserts or loops. */
bool op_layout_pack(const Context& context, Layout& out, const Layout& source)
{
    const int32 count = source.blocks.Num();
    if (count > 4096) return kernel_fail(context, "layout pack: too many blocks");
    PackScratch scratch;
    scratch.sizes.SetNumZeroed(count * 2);
    scratch.positions.SetNumZeroed(count * 2);
    scratch.reductions.SetNumZeroed(count * 2);
    scratch.sorted.SetNumZeroed(count);

    int32_t layout_x = source.max_x, layout_y = source.max_y;
    const uint32_t strategy = source.strategy, method = source.reduction;
    bool use_priority = false;
    int32_t max_x = 0, max_y = 0;
    int64_t area = 0;
    for (int32 i = 0; i < count; ++i) {
        const Block& b = source.blocks[i];
        if (b.size_x > MAX_PACK_WIDTH || b.size_y > MAX_PACK_WIDTH)
            return kernel_fail(context, "layout pack: block too large");
        if (b.priority > 0) use_priority = true;
        if (b.size_x > max_x) max_x = b.size_x;
        if (b.size_y > max_y) max_y = b.size_y;
        area += int64_t(b.size_x) * b.size_y;
        scratch.sizes[i * 2] = b.size_x;
        scratch.sizes[i * 2 + 1] = b.size_y;
    }

    if (strategy == PACK_RESIZEABLE) {
        max_x = round_up_pow2(max_x);
        max_y = round_up_pow2(max_y);
        while (int64_t(max_x) * max_y < area) {
            if (max_x > max_y) max_y *= 2;
            else max_x *= 2;
        }
    } else {
        while (count > int64_t(layout_x) * layout_y) {
            if (layout_x > layout_y) layout_y = layout_y ? layout_y * 2 : 1;
            else layout_x = layout_x ? layout_x * 2 : 1;
        }
        /* Shrink every largest block until the widest, then the tallest, fits. */
        for (int axis = 0; axis < 2; ++axis) {
            int32_t& largest = axis == 0 ? max_x : max_y;
            const int32_t limit = axis == 0 ? layout_x : layout_y;
            while (largest > limit) {
                for (int32 i = 0; i < count; ++i) {
                    if (scratch.sizes[i * 2 + axis] != largest) continue;
                    const Block& b = source.blocks[i];
                    const bool by_two = (b.flags & BLOCK_REDUCE_BY_TWO) != 0;
                    reduction_operation(scratch.sizes[i * 2 + axis], method, by_two);
                    scratch.reductions[i * 2 + axis]++;
                    if (b.flags & BLOCK_REDUCE_BOTH_AXES) {
                        reduction_operation(scratch.sizes[i * 2 + 1 - axis], method, by_two);
                        scratch.reductions[i * 2 + 1 - axis]++;
                    }
                }
                max_x = max_y = 0;
                area = 0;
                for (int32 i = 0; i < count; ++i) {
                    if (scratch.sizes[i * 2] > max_x) max_x = scratch.sizes[i * 2];
                    if (scratch.sizes[i * 2 + 1] > max_y) max_y = scratch.sizes[i * 2 + 1];
                    area += int64_t(scratch.sizes[i * 2]) * scratch.sizes[i * 2 + 1];
                }
            }
        }
        max_x = round_up_pow2(max_x);
        max_y = round_up_pow2(max_y);
        while (int64_t(max_x) * max_y < area && (max_x < layout_x || max_y < layout_y)) {
            if (max_x > max_y) max_y *= 2;
            else max_x *= 2;
        }
    }

    const int32_t best_y = max_y;
    for (int32 i = 0; i < count; ++i) {
        const Block& b = source.blocks[i];
        scratch.sorted[i] = PackBlock{i, {scratch.sizes[i * 2], scratch.sizes[i * 2 + 1]}, b.priority,
                                      (b.flags & BLOCK_REDUCE_BOTH_AXES) != 0, (b.flags & BLOCK_REDUCE_BY_TWO) != 0};
    }
    sort_blocks(scratch.sorted, compare_blocks);

    int32 iterator = 0;
    if (strategy == PACK_FIXED) {
        if (use_priority) sort_blocks(scratch.sorted, compare_blocks_priority);
        for (int32 guard = 0; int64_t(max_x) * max_y < area; ++guard) {
            if (guard > (1 << 20) || !any_reducible(scratch))
                return kernel_fail(context, "layout pack: blocks do not fit");
            reduce_block(scratch, area, iterator, method);
        }
    }
    for (int32 guard = 0;; ++guard) {
        if (use_priority) sort_blocks(scratch.sorted, compare_blocks);
        if (max_x > MAX_PACK_WIDTH) return kernel_fail(context, "layout pack: layout too wide");
        if (set_positions(scratch, best_y, layout_y, max_x, max_y, strategy)) break;
        if (strategy != PACK_FIXED || guard > 4096 || !any_reducible(scratch))
            return kernel_fail(context, "layout pack: blocks do not fit");
        if (use_priority) sort_blocks(scratch.sorted, compare_blocks_priority);
        reduce_block(scratch, area, iterator, method);
    }

    if (max_y > 0xffff) return kernel_fail(context, "layout pack: layout too tall");
    out = source;
    out.grid_x = uint16_t(max_x);
    out.grid_y = uint16_t(max_y);
    out.max_x = uint16_t(layout_x > 0xffff ? 0xffff : layout_x);
    out.max_y = uint16_t(layout_y > 0xffff ? 0xffff : layout_y);
    for (int32 i = 0; i < count; ++i) {
        Block& b = out.blocks[i];
        b.min_x = uint16_t(scratch.positions[i * 2]);
        b.min_y = uint16_t(scratch.positions[i * 2 + 1]);
        b.size_x = uint16_t(scratch.sizes[i * 2]);
        b.size_y = uint16_t(scratch.sizes[i * 2 + 1]);
    }
    return true;
}

bool op_layout_merge(const Context&, Layout& out, const Layout& a, const Layout& b)
{
    out = a;
    for (const Block& block : b.blocks) {
        bool found = false;
        for (const Block& have : out.blocks)
            if (have.id == block.id) { found = true; break; }
        if (!found) out.blocks.Add(block);
    }
    return true;
}

/* Vertices carry the low 32 bits of a block id. */
bool op_layout_remove_blocks(const Context&, Layout& out, const Layout& source, const Mesh& mesh)
{
    TMap<uint32, uint8> used;
    for (uint32 id : mesh.block_ids) used.Add(id, uint8(1));
    out.grid_x = source.grid_x;
    out.grid_y = source.grid_y;
    out.strategy = source.strategy;
    out.reduction = source.reduction;
    out.max_x = source.max_x;
    out.max_y = source.max_y;
    for (const Block& block : source.blocks)
        if (used.Find(uint32(block.id))) out.blocks.Add(block);
    return true;
}

} // namespace custom
} // namespace ages
