// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The mesh distance field brick atlas: which mips are resident. The coarsest mip
// of every instanced mesh always is; finer ones follow the camera within the
// upload budget.
#include <string.h>

#include "sdf_core.hpp"
#include "sdf_view.hpp"

namespace ages::sdf {
namespace {

constexpr uint32_t kWordsPerBrick = 4;  // indirection space per atlas brick (empty cells count too)

bool words_alloc(Atlas& a, uint32_t count, uint32_t* out)
{
    for (uint32_t i = 0; i < a.free_words.size(); ++i) {
        WordRange& r = a.free_words[i];
        if (r.count < count) continue;
        *out = r.offset;
        r.offset += count;
        r.count -= count;
        if (!r.count) a.free_words.remove_at(i);
        return true;
    }
    return false;
}

void words_free(Atlas& a, uint32_t offset, uint32_t count)
{
    if (!count) return;
    uint32_t i = 0;
    while (i < a.free_words.size() && a.free_words[i].offset < offset) ++i;
    if (i > 0 && a.free_words[i - 1].offset + a.free_words[i - 1].count == offset) {
        a.free_words[i - 1].count += count;
        --i;
    } else if (!a.free_words.insert(i, WordRange{offset, count})) {
        return;  // out of memory: the range is lost until the next reset
    }
    if (i + 1 < a.free_words.size() && a.free_words[i].offset + a.free_words[i].count == a.free_words[i + 1].offset) {
        a.free_words[i].count += a.free_words[i + 1].count;
        a.free_words.remove_at(i + 1);
    }
}

uint32_t pack_brick(const Atlas& a, uint32_t brick)
{
    return (brick % a.xy) | ((brick / a.xy % a.xy) << 10) | ((brick / (a.xy * a.xy)) << 20);
}

void unload_mip(Atlas& a, Host host, MeshResidency& r, uint32_t mip)
{
    for (uint32_t i = 0; i < r.brick_count[mip]; ++i) a.free_bricks.push(r.bricks[mip][i]);  // capacity reserved at init
    host.free(r.bricks[mip]);
    r.bricks[mip] = nullptr;
    r.brick_count[mip] = 0;
    words_free(a, r.word_offset[mip], r.word_count[mip]);
    r.word_count[mip] = 0;
}

// Drop finer mips nobody wants until `needed` bricks are free.
void evict(Atlas& a, Host host, uint32_t needed)
{
    for (uint32_t s = 0; s < a.meshes.size() && a.free_bricks.size() < needed; ++s) {
        MeshResidency& r = a.meshes[s];
        const uint32_t keep = r.wanted > 1u ? r.wanted : 1u;
        while (r.resident > keep && a.free_bricks.size() < needed) {
            unload_mip(a, host, r, AGES_SDF_NUM_MIPS - r.resident);
            --r.resident;
        }
    }
}

enum class Load { done, no_room, no_memory };

Load load_mip(Atlas& a, Host host, const Mesh& mesh, MeshResidency& r, uint32_t mip, Plan& plan)
{
    const ages_sdf_asset_mip& m = mesh.mips[mip];
    const uint32_t cells = uint32_t(m.dims[0]) * uint32_t(m.dims[1]) * uint32_t(m.dims[2]);
    if (a.free_bricks.size() < m.brick_count) evict(a, host, m.brick_count);
    if (a.free_bricks.size() < m.brick_count) return Load::no_room;
    if (!plan.indirection.reserve(plan.indirection.size() + cells) ||
        !plan.uploads.reserve(plan.uploads.size() + m.brick_count))
        return Load::no_memory;
    uint32_t* bricks = nullptr;
    if (m.brick_count) {
        bricks = host.alloc<uint32_t>(m.brick_count, AGES_MEM_STATE);
        if (!bricks) return Load::no_memory;
    }
    uint32_t offset = 0;
    if (!words_alloc(a, cells, &offset)) {
        host.free(bricks);
        return Load::no_room;
    }
    for (uint32_t i = 0; i < m.brick_count; ++i) {
        bricks[i] = a.free_bricks.back();
        a.free_bricks.pop();
        Upload u;
        u.record.atlas_brick = pack_brick(a, bricks[i]);
        u.record.data_offset = plan.uploads.size() * AGES_SDF_BRICK_BYTES;
        u.source = mesh.blob + m.brick_offset + uint64_t(i) * AGES_SDF_BRICK_BYTES;
        plan.uploads.push(u);
    }
    const uint32_t* indirection = reinterpret_cast<const uint32_t*>(mesh.blob + m.indirection_offset);
    for (uint32_t c = 0; c < cells; ++c) {
        const uint32_t v = indirection[c] == AGES_SDF_INVALID_BRICK ? AGES_SDF_INVALID_BRICK : pack_brick(a, bricks[indirection[c]]);
        plan.indirection.push(ages_sdf_word_write{offset + c, v});
    }
    r.bricks[mip] = bricks;
    r.brick_count[mip] = m.brick_count;
    r.word_offset[mip] = offset;
    r.word_count[mip] = cells;
    return Load::done;
}

}  // namespace

bool atlas_init(Atlas& a, Host host, uint32_t xy, uint32_t z)
{
    a.xy = xy;
    a.z = z;
    const uint32_t count = xy * xy * z;
    a.words = count * kWordsPerBrick;
    a.free_bricks.init(host);
    a.free_words.init(host);
    a.meshes.init(host);
    if (!a.free_bricks.resize(count) || !a.free_words.push(WordRange{0, a.words})) return false;
    for (uint32_t i = 0; i < count; ++i) a.free_bricks[i] = count - 1u - i;  // brick 0 first
    return true;
}

void atlas_reset(Atlas& a, Host host)
{
    for (uint32_t s = 0; s < a.meshes.size(); ++s)
        for (uint32_t m = 0; m < AGES_SDF_NUM_MIPS; ++m) host.free(a.meshes[s].bricks[m]);
    a.meshes.clear();
    // Within the capacity of atlas_init; if that failed, this may too.
    const uint32_t count = a.free_bricks.resize(a.xy * a.xy * a.z) ? a.free_bricks.size() : 0u;
    for (uint32_t i = 0; i < count; ++i) a.free_bricks[i] = count - 1u - i;
    a.free_words.clear();
    a.free_words.push(WordRange{0, a.words});
    a.pending_bricks = 0;
}

void atlas_release_mesh(Atlas& a, Host host, uint32_t slot)
{
    if (slot >= a.meshes.size()) return;
    MeshResidency& r = a.meshes[slot];
    for (uint32_t m = 0; m < AGES_SDF_NUM_MIPS; ++m) unload_mip(a, host, r, m);
    r.resident = r.wanted = 0;
}

ages_result atlas_plan(View& view, Host host, const Scene& scene, const float camera[3], Plan& plan)
{
    Atlas& a = view.atlas;
    const uint32_t slots = scene.mesh_slots->size();
    if (slots > a.meshes.size() && !a.meshes.resize(slots)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t s = 0; s < a.meshes.size(); ++s) a.meshes[s].wanted = a.meshes[s].gained = 0;
    a.pending_bricks = 0;

    const uint32_t clipmaps = view.desc.clipmap_count ? view.desc.clipmap_count : 4u;
    const float outer = clipmap_half_extent(view, clipmaps - 1u);
    const float inner = clipmap_half_extent(view, clipmaps / 2u ? clipmaps / 2u - 1u : 0u);
    const InstanceTree* tree = scene.tree;
    for (uint32_t i = 0; tree && i < tree->items.size(); ++i) {
        const TreeItem& item = tree->items[i];
        if (!scene.instances.valid(item.id)) continue;
        float center[3], extent[3];
        for (int k = 0; k < 3; ++k) {
            center[k] = (item.instance.bounds_min[k] + item.instance.bounds_max[k]) * 0.5f;
            extent[k] = (item.instance.bounds_max[k] - item.instance.bounds_min[k]) * 0.5f;
        }
        MeshResidency& r = a.meshes[item.instance.mesh];
        const uint32_t wanted = ages_sdf_epic_wanted_mips(camera, inner, outer, center, extent);
        if (wanted > r.wanted) r.wanted = wanted;
    }

    // The coarsest mips are not budgeted: pages composited without them would
    // have holes.
    for (uint32_t s = 0; s < slots; ++s) {
        MeshResidency& r = a.meshes[s];
        if (!r.wanted || r.resident) continue;
        const Load l = load_mip(a, host, (*scene.mesh_slots)[s], r, AGES_SDF_NUM_MIPS - 1u, plan);
        if (l == Load::no_memory) return AGES_ERR_OUT_OF_MEMORY;
        if (l == Load::no_room) return AGES_SDF_ERR_ATLAS_FULL;
        r.resident = 1;
    }
    // Finer mips, one level at a time, whole mips only.
    uint64_t used = 0;
    for (uint32_t level = 2; level <= AGES_SDF_NUM_MIPS; ++level) {
        for (uint32_t s = 0; s < slots; ++s) {
            MeshResidency& r = a.meshes[s];
            if (r.wanted < level || r.resident != level - 1u) continue;
            const uint32_t mip = AGES_SDF_NUM_MIPS - level;
            const uint32_t bricks = (*scene.mesh_slots)[s].mips[mip].brick_count;
            const uint64_t bytes = uint64_t(bricks) * AGES_SDF_BRICK_BYTES;
            if (used && used + bytes > view.desc.upload_budget_bytes) {
                a.pending_bricks += bricks;
                continue;
            }
            const Load l = load_mip(a, host, (*scene.mesh_slots)[s], r, mip, plan);
            if (l == Load::no_memory) return AGES_ERR_OUT_OF_MEMORY;
            if (l == Load::no_room) {
                a.pending_bricks += bricks;
                continue;
            }
            used += bytes;
            r.resident = level;
            r.gained = 1;
        }
    }

    if (!plan.asset_mips.resize(slots * AGES_SDF_NUM_MIPS)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t s = 0; s < slots; ++s) {
        const MeshResidency& r = a.meshes[s];
        for (uint32_t mip = 0; mip < AGES_SDF_NUM_MIPS; ++mip) {
            ages_sdf_gpu_asset_mip& out = plan.asset_mips[s * AGES_SDF_NUM_MIPS + mip];
            memset(&out, 0, sizeof(out));
            if (mip < AGES_SDF_NUM_MIPS - r.resident) continue;
            const ages_sdf_asset_mip& m = (*scene.mesh_slots)[s].mips[mip];
            out.dims_offset = {uint32_t(m.dims[0]), uint32_t(m.dims[1]), uint32_t(m.dims[2]), r.word_offset[mip]};
            out.scale = {m.volume_to_indirection_scale[0], m.volume_to_indirection_scale[1],
                         m.volume_to_indirection_scale[2], m.encode_scale};
            out.add = {m.volume_to_indirection_add[0], m.volume_to_indirection_add[1], m.volume_to_indirection_add[2],
                       m.encode_bias};
        }
    }
    return AGES_OK;
}

}  // namespace ages::sdf
