// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Track A: cooks voxel blocks into the "AVOL" format. Staging keeps only the
// 16^3 tiles that were written; finish() builds mips, keeps every tile whose
// bordered 18^3 content differs from the fallback, and writes the file. Output
// depends only on the voxel values, not on the order they were added.
//
// Struct size/version handling is the caller's job (track C passes full copies).
#include "volume_format.hpp"

namespace ages {
namespace volume {

struct StagedTile {
    uint32_t page;   // x + px * (y + py * z) at its mip
    uint32_t frame;
    uint8_t* data;   // 16^3 voxels of texture A, then 16^3 of texture B
};

struct Builder {
    Host host;
    ages_volume_builder_desc desc;
    uint32_t mips;
    uint32_t bytes_a;                // per voxel
    uint32_t bytes_b;
    uint8_t fallback_a[16];          // encoded
    uint8_t fallback_b[16];
    HashMap64 index;                 // frame << 32 | page -> staged
    Array<StagedTile> staged;        // mip 0
};

namespace {

constexpr uint32_t kRes = AGES_VOLUME_TILE_RES;
constexpr uint32_t kStored = AGES_VOLUME_TILE_STORED;

void encode(uint8_t* dst, int32_t format, uint32_t channels, const float* v)
{
    for (uint32_t c = 0; c < channels; ++c) {
        if (format == AGES_VOLUME_FORMAT_UNORM8) {
            const float x = v[c] < 0.0f ? 0.0f : (v[c] > 1.0f ? 1.0f : v[c]);
            dst[c] = uint8_t(x * 255.0f + 0.5f);
        } else if (format == AGES_VOLUME_FORMAT_FLOAT16) {
            const uint16_t h = float_to_half(v[c]);
            memcpy(dst + c * 2u, &h, 2);
        } else {
            memcpy(dst + c * 4u, &v[c], 4);
        }
    }
}

void decode(const uint8_t* src, int32_t format, uint32_t channels, float v[4])
{
    v[0] = v[1] = v[2] = v[3] = 0.0f;
    for (uint32_t c = 0; c < channels; ++c) {
        if (format == AGES_VOLUME_FORMAT_UNORM8) {
            v[c] = float(src[c]) * (1.0f / 255.0f);
        } else if (format == AGES_VOLUME_FORMAT_FLOAT16) {
            uint16_t h;
            memcpy(&h, src + c * 2u, 2);
            v[c] = half_to_float(h);
        } else {
            memcpy(&v[c], src + c * 4u, 4);
        }
    }
}

uint64_t interior_bytes(const Builder& b) { return uint64_t(kTileInterior) * (b.bytes_a + b.bytes_b); }
uint32_t stored_bytes(const Builder& b) { return kTileStored * (b.bytes_a + b.bytes_b); }

uint8_t* new_tile(const Builder& b)
{
    uint8_t* data = b.host.alloc<uint8_t>(interior_bytes(b), AGES_MEM_TEMP);
    if (!data) return nullptr;
    for (uint32_t i = 0; i < kTileInterior; ++i) {
        memcpy(data + uint64_t(i) * b.bytes_a, b.fallback_a, b.bytes_a);
        memcpy(data + uint64_t(kTileInterior) * b.bytes_a + uint64_t(i) * b.bytes_b, b.fallback_b, b.bytes_b);
    }
    return data;
}

// `tiles` is sorted by page.
const uint8_t* find_tile(const Array<StagedTile>& tiles, uint32_t page)
{
    uint32_t lo = 0, hi = tiles.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2u;
        if (tiles[mid].page < page) lo = mid + 1u;
        else hi = mid;
    }
    return lo < tiles.size() && tiles[lo].page == page ? tiles[lo].data : nullptr;
}

// Pointers to the voxel (g inside the mip's extent) in both textures.
void fetch(const Builder& b, const Array<StagedTile>& level, uint32_t mip, const uint32_t g[3],
           const uint8_t** a, const uint8_t** bb)
{
    const uint32_t px = mip_pages(b.desc.voxels[0], mip);
    const uint32_t py = mip_pages(b.desc.voxels[1], mip);
    const uint32_t page = g[0] / kRes + px * (g[1] / kRes + py * (g[2] / kRes));
    const uint8_t* tile = find_tile(level, page);
    if (!tile) {
        *a = b.fallback_a;
        *bb = b.fallback_b;
        return;
    }
    const uint32_t i = g[0] % kRes + kRes * (g[1] % kRes + kRes * (g[2] % kRes));
    *a = tile + uint64_t(i) * b.bytes_a;
    *bb = tile + uint64_t(kTileInterior) * b.bytes_a + uint64_t(i) * b.bytes_b;
}

// 2x2x2 box filter of level mip-1 into one tile of `mip`.
void downsample(const Builder& b, const Array<StagedTile>& child, uint32_t mip, const uint32_t page[3], uint8_t* out)
{
    uint32_t limit[3];
    for (uint32_t a = 0; a < 3; ++a) limit[a] = mip_voxels(b.desc.voxels[a], mip - 1u) - 1u;
    for (uint32_t i = 0; i < kTileInterior; ++i) {
        const uint32_t local[3] = {i % kRes, (i / kRes) % kRes, i / (kRes * kRes)};
        float sum_a[4] = {0, 0, 0, 0}, sum_b[4] = {0, 0, 0, 0};
        for (uint32_t corner = 0; corner < 8; ++corner) {
            uint32_t g[3];
            for (uint32_t a = 0; a < 3; ++a) {
                g[a] = 2u * (page[a] * kRes + local[a]) + ((corner >> a) & 1u);
                if (g[a] > limit[a]) g[a] = limit[a];
            }
            const uint8_t* pa;
            const uint8_t* pb;
            fetch(b, child, mip - 1u, g, &pa, &pb);
            float va[4], vb[4];
            decode(pa, b.desc.format_a, b.desc.channels_a, va);
            decode(pb, b.desc.format_b, b.desc.channels_b, vb);
            for (uint32_t c = 0; c < 4; ++c) {
                sum_a[c] += va[c];
                sum_b[c] += vb[c];
            }
        }
        for (uint32_t c = 0; c < 4; ++c) {
            sum_a[c] *= 0.125f;
            sum_b[c] *= 0.125f;
        }
        encode(out + uint64_t(i) * b.bytes_a, b.desc.format_a, b.desc.channels_a, sum_a);
        encode(out + uint64_t(kTileInterior) * b.bytes_a + uint64_t(i) * b.bytes_b, b.desc.format_b,
               b.desc.channels_b, sum_b);
    }
}

bool differs(const Builder& b, const uint8_t* voxel, const uint8_t* fallback, int32_t format, uint32_t channels,
             uint32_t bytes)
{
    if (memcmp(voxel, fallback, bytes) == 0) return false;
    float v[4], f[4];
    decode(voxel, format, channels, v);
    decode(fallback, format, channels, f);
    for (uint32_t c = 0; c < channels; ++c) {
        const float d = v[c] - f[c];
        if (d > b.desc.empty_threshold || -d > b.desc.empty_threshold) return true;
    }
    return false;
}

// Fills the 18^3 payload of a page, clamping to the mip's extent. Returns true
// if any voxel differs from the fallback.
bool make_stored(const Builder& b, const Array<StagedTile>& level, uint32_t mip, uint32_t page_index, uint8_t* out,
                 float* out_max_density)
{
    const uint32_t px = mip_pages(b.desc.voxels[0], mip);
    const uint32_t py = mip_pages(b.desc.voxels[1], mip);
    const uint32_t page[3] = {page_index % px, (page_index / px) % py, page_index / (px * py)};
    uint32_t limit[3];
    for (uint32_t a = 0; a < 3; ++a) limit[a] = mip_voxels(b.desc.voxels[a], mip) - 1u;
    const uint32_t density = b.desc.semantic[AGES_VOLUME_SEMANTIC_DENSITY];
    bool any = false;
    float max_density = 0.0f;
    for (uint32_t i = 0; i < kTileStored; ++i) {
        const uint32_t s[3] = {i % kStored, (i / kStored) % kStored, i / (kStored * kStored)};
        uint32_t g[3];
        for (uint32_t a = 0; a < 3; ++a) {
            const int64_t v = int64_t(page[a]) * kRes + int64_t(s[a]) - int64_t(AGES_VOLUME_TILE_BORDER);
            g[a] = v < 0 ? 0u : (v > int64_t(limit[a]) ? limit[a] : uint32_t(v));
        }
        const uint8_t* pa;
        const uint8_t* pb;
        fetch(b, level, mip, g, &pa, &pb);
        memcpy(out + uint64_t(i) * b.bytes_a, pa, b.bytes_a);
        memcpy(out + uint64_t(kTileStored) * b.bytes_a + uint64_t(i) * b.bytes_b, pb, b.bytes_b);
        if (!any)
            any = differs(b, pa, b.fallback_a, b.desc.format_a, b.desc.channels_a, b.bytes_a) ||
                  differs(b, pb, b.fallback_b, b.desc.format_b, b.desc.channels_b, b.bytes_b);
        if (density) {
            float v[4];
            if ((density - 1u) / 4u == 0)
                decode(pa, b.desc.format_a, b.desc.channels_a, v);
            else
                decode(pb, b.desc.format_b, b.desc.channels_b, v);
            const float d = v[(density - 1u) % 4u];
            if (d > max_density) max_density = d;
        }
    }
    if (out_max_density) *out_max_density = max_density;
    return any;
}

struct Kept {
    uint32_t page;
    float max_density;
};

struct FrameData {
    Array<StagedTile> level[AGES_VOLUME_MAX_MIPS];  // level 0 borrows the staged data
    Array<Kept> kept[AGES_VOLUME_MAX_MIPS];
};

bool page_less(const StagedTile& x, const StagedTile& y) { return x.page < y.page; }
bool u32_less(const uint32_t& x, const uint32_t& y) { return x < y; }

void free_frames(const Builder& b, Array<FrameData*>& frames)
{
    for (uint32_t f = 0; f < frames.size(); ++f) {
        FrameData* d = frames[f];
        if (!d) continue;
        for (uint32_t m = 1; m < AGES_VOLUME_MAX_MIPS; ++m)
            for (uint32_t i = 0; i < d->level[m].size(); ++i) b.host.free(d->level[m][i].data);
        b.host.destroy(d);
    }
    frames.clear();
}

ages_result build_levels(const Builder& b, uint32_t frame, FrameData& d, Array<uint32_t>& scratch)
{
    for (uint32_t m = 1; m < b.mips; ++m) {
        const uint32_t cx = mip_pages(b.desc.voxels[0], m - 1u), cy = mip_pages(b.desc.voxels[1], m - 1u);
        const uint32_t px = mip_pages(b.desc.voxels[0], m), py = mip_pages(b.desc.voxels[1], m);
        scratch.clear();
        for (uint32_t i = 0; i < d.level[m - 1u].size(); ++i) {
            const uint32_t p = d.level[m - 1u][i].page;
            const uint32_t x = (p % cx) / 2u, y = ((p / cx) % cy) / 2u, z = (p / (cx * cy)) / 2u;
            if (!scratch.push(x + px * (y + py * z))) return AGES_ERR_OUT_OF_MEMORY;
        }
        sort_inplace(scratch.data(), scratch.size(), u32_less);
        for (uint32_t i = 0; i < scratch.size(); ++i) {
            if (i && scratch[i] == scratch[i - 1u]) continue;
            StagedTile t = {scratch[i], frame, new_tile(b)};
            if (!t.data) return AGES_ERR_OUT_OF_MEMORY;
            const uint32_t page[3] = {t.page % px, (t.page / px) % py, t.page / (px * py)};
            downsample(b, d.level[m - 1u], m, page, t.data);
            if (!d.level[m].push(t)) {
                b.host.free(t.data);
                return AGES_ERR_OUT_OF_MEMORY;
            }
        }
    }
    return AGES_OK;
}

// A tile is kept when its bordered content differs, so the candidates are the
// written pages and their 26 neighbours.
ages_result select_tiles(const Builder& b, FrameData& d, Array<uint32_t>& scratch, uint8_t* payload)
{
    for (uint32_t m = 0; m < b.mips; ++m) {
        const uint32_t pages[3] = {mip_pages(b.desc.voxels[0], m), mip_pages(b.desc.voxels[1], m),
                                   mip_pages(b.desc.voxels[2], m)};
        scratch.clear();
        for (uint32_t i = 0; i < d.level[m].size(); ++i) {
            const uint32_t p = d.level[m][i].page;
            const int32_t c[3] = {int32_t(p % pages[0]), int32_t((p / pages[0]) % pages[1]),
                                  int32_t(p / (pages[0] * pages[1]))};
            for (int32_t n = 0; n < 27; ++n) {
                const int32_t x = c[0] + n % 3 - 1, y = c[1] + (n / 3) % 3 - 1, z = c[2] + n / 9 - 1;
                if (x < 0 || y < 0 || z < 0 || x >= int32_t(pages[0]) || y >= int32_t(pages[1]) ||
                    z >= int32_t(pages[2]))
                    continue;
                if (!scratch.push(uint32_t(x) + pages[0] * (uint32_t(y) + pages[1] * uint32_t(z))))
                    return AGES_ERR_OUT_OF_MEMORY;
            }
        }
        sort_inplace(scratch.data(), scratch.size(), u32_less);
        for (uint32_t i = 0; i < scratch.size(); ++i) {
            if (i && scratch[i] == scratch[i - 1u]) continue;
            Kept k = {scratch[i], 0.0f};
            if (!make_stored(b, d.level[m], m, k.page, payload, &k.max_density)) continue;
            if (!d.kept[m].push(k)) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    return AGES_OK;
}

uint64_t align8(uint64_t v) { return (v + 7u) & ~uint64_t(7); }

ages_result write_file(const Builder& b, Array<FrameData*>& frames, uint8_t* payload, Array<uint8_t>& meta,
                       const ages_writer& out)
{
    const uint32_t frame_count = b.desc.frame_count;
    const uint32_t tile_bytes = stored_bytes(b);
    const uint64_t frame_table = sizeof(ages_volume_file_header);

    // Sizes first, then fill.
    uint64_t offset = frame_table + uint64_t(frame_count) * sizeof(ages_volume_file_frame);
    uint64_t total_tiles = 0;
    for (uint32_t f = 0; f < frame_count; ++f) {
        uint64_t count = 0;
        for (uint32_t m = 0; m < b.mips; ++m) {
            offset += uint64_t(page_count(b.desc.voxels, m)) * 4u;
            count += frames[f]->kept[m].size();
        }
        offset = align8(offset) + count * sizeof(ages_volume_file_tile);
        total_tiles += count;
    }
    const uint64_t metadata_bytes = align8(offset);
    if (metadata_bytes > 0x7FFFFFFFull) return AGES_ERR_UNSUPPORTED;
    if (!meta.resize(uint32_t(metadata_bytes))) return AGES_ERR_OUT_OF_MEMORY;

    offset = frame_table + uint64_t(frame_count) * sizeof(ages_volume_file_frame);
    uint64_t payload_offset = metadata_bytes;
    for (uint32_t f = 0; f < frame_count; ++f) {
        FrameData& d = *frames[f];
        ages_volume_file_frame frame = {};
        for (uint32_t m = 0; m < b.mips; ++m) {
            frame.page_offset[m] = offset;
            offset += uint64_t(page_count(b.desc.voxels, m)) * 4u;
        }
        offset = align8(offset);
        frame.tile_table_offset = offset;
        for (uint32_t m = 0; m < b.mips; ++m) {
            const uint32_t px = mip_pages(b.desc.voxels[0], m), py = mip_pages(b.desc.voxels[1], m);
            for (uint32_t i = 0; i < d.kept[m].size(); ++i) {
                const Kept k = d.kept[m][i];
                ages_volume_file_tile t = {};
                t.mip = m;
                t.coord = (k.page % px) | (((k.page / px) % py) << 8) | ((k.page / (px * py)) << 16);
                t.payload_offset = payload_offset;
                t.payload_bytes = tile_bytes;
                t.max_density = k.max_density;
                memcpy(meta.data() + offset, &t, sizeof(t));
                offset += sizeof(t);
                payload_offset += tile_bytes;
                const uint32_t entry = ++frame.tile_count;
                memcpy(meta.data() + frame.page_offset[m] + uint64_t(k.page) * 4u, &entry, 4);
                if (k.max_density > frame.max_density) frame.max_density = k.max_density;
            }
        }
        memcpy(meta.data() + frame_table + uint64_t(f) * sizeof(frame), &frame, sizeof(frame));
    }

    ages_volume_file_header h = {};
    h.magic = AGES_VOLUME_FILE_MAGIC;
    h.version = AGES_VOLUME_FILE_VERSION;
    h.header_bytes = sizeof(h);
    h.metadata_bytes = metadata_bytes;
    h.file_bytes = metadata_bytes + total_tiles * tile_bytes;
    memcpy(h.voxels, b.desc.voxels, sizeof(h.voxels));
    h.mip_count = b.mips;
    h.frame_count = frame_count;
    h.frames_per_second = b.desc.frames_per_second;
    h.voxel_size_m = b.desc.voxel_size_m;
    memcpy(h.origin_m, b.desc.origin_m, sizeof(h.origin_m));
    h.format_a = b.desc.format_a;
    h.format_b = b.desc.format_b;
    h.channels_a = b.desc.channels_a;
    h.channels_b = b.desc.channels_b;
    memcpy(h.semantic, b.desc.semantic, sizeof(h.semantic));
    memcpy(h.fallback_a, b.desc.fallback_a, sizeof(h.fallback_a));
    memcpy(h.fallback_b, b.desc.fallback_b, sizeof(h.fallback_b));
    h.frame_table_offset = frame_table;

    // The hash covers everything after the header, so payloads are generated twice.
    uint64_t hash = fnv1a64(meta.data() + sizeof(h), metadata_bytes - sizeof(h));
    for (uint32_t f = 0; f < frame_count; ++f)
        for (uint32_t m = 0; m < b.mips; ++m)
            for (uint32_t i = 0; i < frames[f]->kept[m].size(); ++i) {
                make_stored(b, frames[f]->level[m], m, frames[f]->kept[m][i].page, payload, nullptr);
                hash = fnv1a64(payload, tile_bytes, hash);
            }
    h.content_hash = hash;
    memcpy(meta.data(), &h, sizeof(h));

    ages_result r = out.write(out.user, meta.data(), metadata_bytes);
    if (r != AGES_OK) return r;
    for (uint32_t f = 0; f < frame_count; ++f)
        for (uint32_t m = 0; m < b.mips; ++m)
            for (uint32_t i = 0; i < frames[f]->kept[m].size(); ++i) {
                make_stored(b, frames[f]->level[m], m, frames[f]->kept[m][i].page, payload, nullptr);
                r = out.write(out.user, payload, tile_bytes);
                if (r != AGES_OK) return r;
            }
    return AGES_OK;
}

Builder* builder_get(Context& c, ages_volume_builder id)
{
    return c.builder_ids.valid(id.id) ? c.builders[HandlePool::index(id.id)] : nullptr;
}

void builder_free(Builder* b)
{
    for (uint32_t i = 0; i < b->staged.size(); ++i) b->host.free(b->staged[i].data);
    const Host host = b->host;
    host.destroy(b);
}

}  // namespace

ages_result builder_create(Context& c, const ages_volume_builder_desc& desc, ages_volume_builder* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    for (uint32_t a = 0; a < 3; ++a)
        if (desc.voxels[a] < 1 || desc.voxels[a] > AGES_VOLUME_MAX_RESOLUTION) return AGES_ERR_INVALID_ARG;
    if (desc.frame_count < 1 || desc.frame_count > AGES_VOLUME_MAX_FRAMES || desc.flags != 0 ||
        desc.format_a == AGES_VOLUME_FORMAT_NONE || !format_valid(desc.format_a, desc.channels_a) ||
        !format_valid(desc.format_b, desc.channels_b) ||
        !semantics_valid(desc.semantic, desc.channels_a, desc.channels_b))
        return AGES_ERR_INVALID_ARG;
    if (!is_finite(&desc.frames_per_second, 1) || !is_finite(&desc.voxel_size_m, 1) || !is_finite(desc.origin_m, 3) ||
        !is_finite(desc.fallback_a, 4) || !is_finite(desc.fallback_b, 4) || !is_finite(&desc.empty_threshold, 1) ||
        desc.frames_per_second < 0.0f || !(desc.voxel_size_m > 0.0f) || desc.empty_threshold < 0.0f)
        return AGES_ERR_INVALID_ARG;
    if (c.builder_ids.size() >= AGES_VOLUME_MAX_BUILDERS) return AGES_ERR_STATE;

    Builder* b = c.host.create<Builder>();
    if (!b) return AGES_ERR_OUT_OF_MEMORY;
    b->host = c.host;
    b->desc = desc;
    b->mips = mip_count_for(desc.voxels);
    b->bytes_a = desc.channels_a * format_bytes(desc.format_a);
    b->bytes_b = desc.channels_b * format_bytes(desc.format_b);
    memset(b->fallback_a, 0, sizeof(b->fallback_a));
    memset(b->fallback_b, 0, sizeof(b->fallback_b));
    encode(b->fallback_a, desc.format_a, desc.channels_a, desc.fallback_a);
    encode(b->fallback_b, desc.format_b, desc.channels_b, desc.fallback_b);
    b->index.init(c.host);
    b->staged.init(c.host, AGES_MEM_TEMP);

    const uint64_t id = c.builder_ids.alloc();
    if (id == AGES_NULL_ID ||
        (HandlePool::index(id) >= c.builders.size() && !c.builders.resize(HandlePool::index(id) + 1u))) {
        if (id != AGES_NULL_ID) c.builder_ids.free(id);
        builder_free(b);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    c.builders[HandlePool::index(id)] = b;
    out->id = id;
    return AGES_OK;
}

ages_result builder_destroy(Context& c, ages_volume_builder id)
{
    Builder* b = builder_get(c, id);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    builder_free(b);
    c.builders[HandlePool::index(id.id)] = nullptr;
    c.builder_ids.free(id.id);
    return AGES_OK;
}

ages_result builder_add_voxels(Context& c, ages_volume_builder id, uint32_t frame, uint32_t texture,
                               const ages_volume_box& box, const ages_cview& voxels)
{
    Builder* b = builder_get(c, id);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (frame >= b->desc.frame_count || texture > AGES_VOLUME_TEXTURE_B) return AGES_ERR_INVALID_ARG;
    const bool second = texture == AGES_VOLUME_TEXTURE_B;
    const uint32_t channels = second ? b->desc.channels_b : b->desc.channels_a;
    const int32_t format = second ? b->desc.format_b : b->desc.format_a;
    if (channels == 0) return AGES_ERR_INVALID_ARG;
    for (uint32_t a = 0; a < 3; ++a)
        if (box.dims[a] == 0 || box.min[a] >= b->desc.voxels[a] || box.dims[a] > b->desc.voxels[a] - box.min[a])
            return AGES_ERR_INVALID_ARG;
    const uint64_t count = uint64_t(box.dims[0]) * box.dims[1] * box.dims[2];
    if (!voxels.data || voxels.stride < channels * 4u || voxels.count < count) return AGES_ERR_INVALID_ARG;

    // Reject non-finite input before anything is written.
    const uint8_t* src = static_cast<const uint8_t*>(voxels.data);
    for (uint64_t i = 0; i < count; ++i) {
        float v[4] = {0, 0, 0, 0};
        memcpy(v, src + i * voxels.stride, size_t(channels) * 4u);
        if (!is_finite(v, channels)) return AGES_ERR_INVALID_ARG;
    }

    const uint32_t px = mip_pages(b->desc.voxels[0], 0), py = mip_pages(b->desc.voxels[1], 0);
    uint32_t last_page = kNone;
    uint8_t* tile = nullptr;
    uint64_t i = 0;
    for (uint32_t z = box.min[2]; z < box.min[2] + box.dims[2]; ++z)
        for (uint32_t y = box.min[1]; y < box.min[1] + box.dims[1]; ++y)
            for (uint32_t x = box.min[0]; x < box.min[0] + box.dims[0]; ++x, ++i) {
                const uint32_t page = x / kRes + px * (y / kRes + py * (z / kRes));
                if (page != last_page) {
                    const uint64_t key = (uint64_t(frame) << 32) | page;
                    uint32_t at = 0;
                    if (b->index.find(key, &at)) {
                        tile = b->staged[at].data;
                    } else {
                        StagedTile t = {page, frame, new_tile(*b)};
                        if (!t.data || !b->staged.push(t)) {
                            b->host.free(t.data);
                            return AGES_ERR_OUT_OF_MEMORY;
                        }
                        if (!b->index.set(key, b->staged.size() - 1u)) {
                            b->host.free(t.data);
                            b->staged.pop();
                            return AGES_ERR_OUT_OF_MEMORY;
                        }
                        tile = t.data;
                    }
                    last_page = page;
                }
                const uint32_t local = x % kRes + kRes * (y % kRes + kRes * (z % kRes));
                uint8_t* dst = second ? tile + uint64_t(kTileInterior) * b->bytes_a + uint64_t(local) * b->bytes_b
                                      : tile + uint64_t(local) * b->bytes_a;
                float v[4] = {0, 0, 0, 0};
                memcpy(v, src + i * voxels.stride, size_t(channels) * 4u);
                encode(dst, format, channels, v);
            }
    return AGES_OK;
}

ages_result builder_finish(Context& c, ages_volume_builder id, const ages_writer& out)
{
    Builder* b = builder_get(c, id);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (!out.write) return AGES_ERR_INVALID_ARG;

    Array<FrameData*> frames;
    Array<uint32_t> scratch;
    Array<uint8_t> meta;
    frames.init(c.host, AGES_MEM_TEMP);
    scratch.init(c.host, AGES_MEM_TEMP);
    meta.init(c.host, AGES_MEM_TEMP);
    uint8_t* payload = c.host.alloc<uint8_t>(stored_bytes(*b), AGES_MEM_TEMP);

    ages_result r = payload && frames.resize(b->desc.frame_count) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t f = 0; r == AGES_OK && f < b->desc.frame_count; ++f) {
        FrameData* d = c.host.create<FrameData>();
        if (!d) {
            r = AGES_ERR_OUT_OF_MEMORY;
            break;
        }
        frames[f] = d;
        for (uint32_t m = 0; m < AGES_VOLUME_MAX_MIPS; ++m) {
            d->level[m].init(c.host, AGES_MEM_TEMP);
            d->kept[m].init(c.host, AGES_MEM_TEMP);
        }
    }
    for (uint32_t i = 0; r == AGES_OK && i < b->staged.size(); ++i)
        if (!frames[b->staged[i].frame]->level[0].push(b->staged[i])) r = AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t f = 0; r == AGES_OK && f < b->desc.frame_count; ++f) {
        FrameData& d = *frames[f];
        sort_inplace(d.level[0].data(), d.level[0].size(), page_less);
        r = build_levels(*b, f, d, scratch);
        if (r == AGES_OK) r = select_tiles(*b, d, scratch, payload);
    }
    if (r == AGES_OK) r = write_file(*b, frames, payload, meta, out);

    free_frames(*b, frames);
    c.host.free(payload);
    return r;
}

void builders_clear(Context& c)
{
    for (uint32_t i = 0; i < c.builders.size(); ++i)
        if (c.builders[i]) builder_free(c.builders[i]);
    c.builders.reset();
    c.builder_ids.clear();
}

}  // namespace volume
}  // namespace ages
