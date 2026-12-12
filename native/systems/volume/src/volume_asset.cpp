// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Track A: validation and registration of cooked sparse volumes. The blob is
// untrusted: every offset, count and size is checked before it is used.
#include "volume_format.hpp"

namespace ages {
namespace volume {
namespace {

// offset + length <= limit, without overflow.
bool in_range(uint64_t offset, uint64_t length, uint64_t limit)
{
    return offset <= limit && length <= limit - offset;
}

}  // namespace

ages_result parse_metadata(const uint8_t* data, uint64_t size, ages_volume_asset_info* info)
{
    if (!data || !info || size < sizeof(ages_volume_file_header)) return AGES_ERR_CORRUPT_DATA;
    const ages_volume_file_header h = read_header(data);
    if (h.magic != AGES_VOLUME_FILE_MAGIC) return AGES_ERR_CORRUPT_DATA;
    if (h.version != AGES_VOLUME_FILE_VERSION) return AGES_ERR_VERSION;
    if (h.header_bytes != sizeof(h) || h.flags != 0) return AGES_ERR_CORRUPT_DATA;
    if (h.metadata_bytes < sizeof(h) || h.metadata_bytes > size || h.metadata_bytes > h.file_bytes)
        return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < 3; ++i)
        if (h.voxels[i] < 1 || h.voxels[i] > AGES_VOLUME_MAX_RESOLUTION) return AGES_ERR_CORRUPT_DATA;
    if (h.frame_count < 1 || h.frame_count > AGES_VOLUME_MAX_FRAMES) return AGES_ERR_CORRUPT_DATA;
    if (h.mip_count != mip_count_for(h.voxels)) return AGES_ERR_CORRUPT_DATA;
    if (h.format_a == AGES_VOLUME_FORMAT_NONE || !format_valid(h.format_a, h.channels_a) ||
        !format_valid(h.format_b, h.channels_b))
        return AGES_ERR_CORRUPT_DATA;
    if (!semantics_valid(h.semantic, h.channels_a, h.channels_b)) return AGES_ERR_CORRUPT_DATA;
    if (!is_finite(&h.frames_per_second, 1) || !is_finite(&h.voxel_size_m, 1) || !is_finite(h.origin_m, 3) ||
        !is_finite(h.fallback_a, 4) || !is_finite(h.fallback_b, 4) || h.frames_per_second < 0.0f ||
        !(h.voxel_size_m > 0.0f))
        return AGES_ERR_CORRUPT_DATA;

    const uint64_t meta = h.metadata_bytes;
    if (h.frame_table_offset < sizeof(h) ||
        !in_range(h.frame_table_offset, uint64_t(h.frame_count) * sizeof(ages_volume_file_frame), meta))
        return AGES_ERR_CORRUPT_DATA;

    const uint64_t tile_bytes = uint64_t(kTileStored) *
        (h.channels_a * format_bytes(h.format_a) + h.channels_b * format_bytes(h.format_b));
    uint64_t total_tiles = 0;
    uint64_t root_tiles = 0;
    float max_density = 0.0f;

    for (uint32_t f = 0; f < h.frame_count; ++f) {
        const ages_volume_file_frame frame = read_frame(data, h.frame_table_offset, f);
        uint64_t total_pages = 0;
        for (uint32_t m = 0; m < AGES_VOLUME_MAX_MIPS; ++m) {
            if (m >= h.mip_count) {
                if (frame.page_offset[m] != 0) return AGES_ERR_CORRUPT_DATA;
                continue;
            }
            const uint64_t pages = page_count(h.voxels, m);
            if (frame.page_offset[m] < sizeof(h) || !in_range(frame.page_offset[m], pages * 4u, meta))
                return AGES_ERR_CORRUPT_DATA;
            total_pages += pages;
        }
        if (frame.tile_count > total_pages || !is_finite(&frame.max_density, 1) ||
            (frame.tile_count &&
             (frame.tile_table_offset < sizeof(h) ||
              !in_range(frame.tile_table_offset, uint64_t(frame.tile_count) * sizeof(ages_volume_file_tile), meta))))
            return AGES_ERR_CORRUPT_DATA;

        for (uint32_t i = 0; i < frame.tile_count; ++i) {
            const ages_volume_file_tile t = read_tile(data, frame, i);
            if (t.mip >= h.mip_count || (t.coord >> 24) != 0) return AGES_ERR_CORRUPT_DATA;
            const uint32_t c[3] = {t.coord & 0xFFu, (t.coord >> 8) & 0xFFu, (t.coord >> 16) & 0xFFu};
            for (uint32_t a = 0; a < 3; ++a)
                if (c[a] >= mip_pages(h.voxels[a], t.mip)) return AGES_ERR_CORRUPT_DATA;
            if (t.payload_bytes != tile_bytes || t.payload_offset < meta ||
                !in_range(t.payload_offset, t.payload_bytes, h.file_bytes) || !is_finite(&t.max_density, 1))
                return AGES_ERR_CORRUPT_DATA;
            if (t.mip == h.mip_count - 1u) ++root_tiles;
        }

        // Every non-zero page names a tile of that mip and coordinate, and the
        // number of them equals tile_count, so each tile is referenced once.
        uint32_t referenced = 0;
        for (uint32_t m = 0; m < h.mip_count; ++m) {
            const uint32_t px = mip_pages(h.voxels[0], m);
            const uint32_t py = mip_pages(h.voxels[1], m);
            const uint32_t pages = page_count(h.voxels, m);
            for (uint32_t p = 0; p < pages; ++p) {
                const uint32_t entry = read_page(data, frame, m, p);
                if (entry == 0) continue;
                if (entry > frame.tile_count) return AGES_ERR_CORRUPT_DATA;
                const ages_volume_file_tile t = read_tile(data, frame, entry - 1u);
                const uint32_t coord = (p % px) | ((p / px % py) << 8) | ((p / (px * py)) << 16);
                if (t.mip != m || t.coord != coord) return AGES_ERR_CORRUPT_DATA;
                ++referenced;
            }
        }
        if (referenced != frame.tile_count) return AGES_ERR_CORRUPT_DATA;
        total_tiles += frame.tile_count;
        if (frame.max_density > max_density) max_density = frame.max_density;
    }
    if (total_tiles > 0xFFFFFFFFull) return AGES_ERR_CORRUPT_DATA;

    ages_volume_asset_info out = {};
    out.size = sizeof(out);
    out.version = AGES_VOLUME_ASSET_INFO_VERSION;
    out.content_hash = h.content_hash;
    memcpy(out.voxels, h.voxels, sizeof(out.voxels));
    out.mip_count = h.mip_count;
    out.frame_count = h.frame_count;
    out.format_a = h.format_a;
    out.format_b = h.format_b;
    out.channels_a = h.channels_a;
    out.channels_b = h.channels_b;
    out.voxel_size_m = h.voxel_size_m;
    memcpy(out.origin_m, h.origin_m, sizeof(out.origin_m));
    out.max_density = max_density;
    out.root_tile_count = uint32_t(root_tiles);
    out.tile_count = uint32_t(total_tiles);
    out.metadata_bytes = h.metadata_bytes;
    memcpy(out.semantic, h.semantic, sizeof(out.semantic));
    *info = out;
    return AGES_OK;
}

const Asset* asset_find(const Context& c, uint64_t id)
{
    uint32_t index = 0;
    if (!c.asset_index.find(id, &index) || index >= c.assets.size()) return nullptr;
    return c.assets[index];
}

ages_result asset_register(Context& c, uint64_t id, const ages_cview& metadata)
{
    if (!metadata.data || metadata.stride != 1) return AGES_ERR_INVALID_ARG;
    const uint8_t* bytes = static_cast<const uint8_t*>(metadata.data);
    ages_volume_asset_info info;
    const ages_result parsed = parse_metadata(bytes, metadata.count, &info);
    if (parsed != AGES_OK) return parsed;

    uint32_t index = 0;
    const bool exists = c.asset_index.find(id, &index);
    if (exists) {
        if (c.assets[index]->users != 0) return AGES_ERR_STATE;
    } else {
        for (index = 0; index < c.assets.size() && c.assets[index]; ++index) {}
        if (index >= AGES_VOLUME_MAX_ASSETS) return AGES_ERR_STATE;
        if (index == c.assets.size() && !c.assets.push(nullptr)) return AGES_ERR_OUT_OF_MEMORY;
    }

    uint8_t* copy = c.host.alloc<uint8_t>(info.metadata_bytes, AGES_MEM_ASSET);
    if (!copy) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(copy, bytes, size_t(info.metadata_bytes));

    if (exists) {
        Asset* a = c.assets[index];
        c.host.free(a->metadata);
        a->metadata = copy;
        a->info = info;
        return AGES_OK;
    }
    Asset* a = c.host.create<Asset>();
    if (!a || !c.asset_index.set(id, index)) {
        c.host.destroy(a);
        c.host.free(copy);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    a->id = id;
    a->info = info;
    a->metadata = copy;
    a->users = 0;
    c.assets[index] = a;
    return AGES_OK;
}

ages_result asset_unregister(Context& c, uint64_t id)
{
    uint32_t index = 0;
    if (!c.asset_index.find(id, &index)) return AGES_ERR_NOT_FOUND;
    Asset* a = c.assets[index];
    if (a->users != 0) return AGES_ERR_STATE;
    c.host.free(a->metadata);
    c.host.destroy(a);
    c.assets[index] = nullptr;
    c.asset_index.erase(id);
    return AGES_OK;
}

// Shutdown only: ignores users.
void assets_clear(Context& c)
{
    for (uint32_t i = 0; i < c.assets.size(); ++i) {
        Asset* a = c.assets[i];
        if (!a) continue;
        c.host.free(a->metadata);
        c.host.destroy(a);
    }
    c.assets.reset();
    c.asset_index.clear();
}

}  // namespace volume
}  // namespace ages
