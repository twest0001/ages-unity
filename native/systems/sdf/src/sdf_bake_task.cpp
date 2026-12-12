// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One bake: mesh copy and BVH, per-cell brick results, blob assembly. The
// distance field rules themselves are in epic/sdf_bake.cpp.
#include <string.h>

#include "sdf_core.hpp"

namespace ages::sdf {

struct Bake {
    TriangleBvh bvh;
    ages_sdf_epic_layout layout;
    float directions[AGES_SDF_EPIC_DIRECTION_COUNT][3];
    uint32_t cells[AGES_SDF_NUM_MIPS];
    uint32_t total_cells;
    uint32_t flags;            // AGES_SDF_ASSET_*
    float meters_per_unit;
    uint8_t* voxels;           // total_cells * AGES_SDF_BRICK_BYTES
    uint8_t* result;           // per cell: 0 not run, 1 empty, 2 stored
    uint8_t* blob;
    uint64_t blob_size;
};

namespace {

constexpr uint64_t kMaxCells = (1ull << 30) / AGES_SDF_BRICK_BYTES;  // 1 GiB of voxels

Bake* bake_from(ages_plugin_ctx* ctx, ages_sdf_bake handle, uint32_t* out_slot = nullptr)
{
    if (!ctx) return nullptr;
    const uint32_t slot = uint32_t(handle.id) - 1u;
    if (slot >= AGES_SDF_MAX_BAKES || ctx->bake_generation[slot] != uint32_t(handle.id >> 32)) return nullptr;
    if (out_slot) *out_slot = slot;
    return ctx->bake_slots[slot];
}

float closest_cb(const void* user, const float point[3], float max_distance)
{
    const float sq = triangle_closest_sq(static_cast<const Bake*>(user)->bvh, point, max_distance * max_distance);
    return dmath::sqrt(sq);
}

int32_t first_hit_cb(const void* user, const float origin[3], const float dir[3], ages_sdf_epic_hit* out)
{
    bool back = false, two_sided = false;
    if (!triangle_first_hit(static_cast<const Bake*>(user)->bvh, origin, dir, &back, &two_sided)) return 0;
    out->back_face = back ? 1u : 0u;
    out->two_sided = two_sided ? 1u : 0u;
    return 1;
}

uint64_t align8(uint64_t v) { return (v + 7u) & ~uint64_t(7); }

}  // namespace

void bake_free(ages_plugin_ctx& ctx, uint32_t slot)
{
    Bake* b = ctx.bake_slots[slot];
    if (!b) return;
    ctx.host.free(b->voxels);
    ctx.host.free(b->result);
    ctx.host.free(b->blob);
    ctx.host.destroy(b);
    ctx.bake_slots[slot] = nullptr;
    ++ctx.bake_generation[slot];
}

ages_result AGES_CALL default_bake_settings(ages_plugin_ctx* ctx, ages_sdf_bake_settings* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    const float mpu = ctx->host.space().meters_per_unit;
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_SDF_BAKE_SETTINGS_VERSION;
    out->voxels_per_unit = 20.0f * mpu;  // UE: 0.2 voxels per centimetre  AGES-AXIS-OK: unit conversion
    out->resolution_scale = 1.0f;
    out->max_resolution = 256;
    out->min_half_extent = 0.01f / mpu;
    return AGES_OK;
}

ages_result AGES_CALL bake_begin(ages_plugin_ctx* ctx, const ages_sdf_mesh_input* mesh,
                                 const ages_sdf_bake_settings* settings, ages_sdf_bake* out_bake)
{
    if (!ctx || !mesh || !settings || !out_bake) return AGES_ERR_INVALID_ARG;
    out_bake->id = AGES_NULL_ID;
    if (mesh->size < sizeof(*mesh) || settings->size < sizeof(*settings)) return AGES_ERR_INVALID_ARG;
    if (mesh->version != AGES_SDF_MESH_INPUT_VERSION || settings->version != AGES_SDF_BAKE_SETTINGS_VERSION)
        return AGES_ERR_VERSION;

    ages_sdf_bake_settings s = *settings;
    if (!finite(s.voxels_per_unit) || !(s.voxels_per_unit > 0.0f) || !finite(s.resolution_scale) ||
        !(s.resolution_scale > 0.0f) || s.max_resolution < 1u || s.max_resolution > 8192u ||
        !finite(s.min_half_extent) || s.min_half_extent < 0.0f)
        return AGES_ERR_INVALID_ARG;
    const float mpu = ctx->host.space().meters_per_unit;
    if (s.min_half_extent == 0.0f) s.min_half_extent = 0.01f / mpu;

    const ages_cview& pos = mesh->positions;
    const ages_cview& idx = mesh->indices;
    const ages_cview& flg = mesh->triangle_flags;
    if (!pos.data || pos.stride < sizeof(ages_vec3) || !idx.data || idx.stride < sizeof(uint32_t) ||
        idx.count < 3u || idx.count % 3u != 0)
        return AGES_ERR_INVALID_ARG;
    if (idx.count / 3u > AGES_SDF_MAX_TRIANGLES) return AGES_SDF_ERR_TOO_LARGE;
    const uint32_t tri_count = uint32_t(idx.count / 3u);
    if (flg.data && (flg.stride < 1u || flg.count < tri_count)) return AGES_ERR_INVALID_ARG;

    Array<Triangle> triangles(ctx->host, AGES_MEM_TEMP);
    if (!triangles.reserve(tri_count)) return AGES_ERR_OUT_OF_MEMORY;
    float lo[3] = {3.4e38f, 3.4e38f, 3.4e38f}, hi[3] = {-3.4e38f, -3.4e38f, -3.4e38f};
    uint32_t two_sided = 0;
    for (uint32_t t = 0; t < tri_count; ++t) {
        ages_vec3 v[3];
        for (int k = 0; k < 3; ++k) {
            uint32_t i;
            memcpy(&i, static_cast<const uint8_t*>(idx.data) + (uint64_t(t) * 3u + uint32_t(k)) * idx.stride, 4);
            if (i >= pos.count) return AGES_ERR_INVALID_ARG;
            memcpy(&v[k], static_cast<const uint8_t*>(pos.data) + uint64_t(i) * pos.stride, sizeof(ages_vec3));
            if (!finite(v[k].x) || !finite(v[k].y) || !finite(v[k].z)) return AGES_ERR_INVALID_ARG;
        }
        if (s.flags & AGES_SDF_BAKE_FRONT_AC_AB) {
            const ages_vec3 swap = v[1];
            v[1] = v[2];
            v[2] = swap;
        }
        if (!(dmath::length_sq(dmath::cross(dmath::sub(v[1], v[0]), dmath::sub(v[2], v[0]))) > 0.0f)) continue;
        Triangle tri{v[0], v[1], v[2], (s.flags & AGES_SDF_BAKE_TWO_SIDED) ? 1u : 0u};
        if (flg.data && (static_cast<const uint8_t*>(flg.data)[uint64_t(t) * flg.stride] & AGES_SDF_TRIANGLE_TWO_SIDED))
            tri.two_sided = 1u;
        two_sided += tri.two_sided;
        for (int k = 0; k < 3; ++k) {
            const float p[3] = {v[k].x, v[k].y, v[k].z};
            for (int a = 0; a < 3; ++a) {
                if (p[a] < lo[a]) lo[a] = p[a];
                if (p[a] > hi[a]) hi[a] = p[a];
            }
        }
        triangles.push(tri);  // reserved above
    }
    if (triangles.empty()) return AGES_ERR_INVALID_ARG;

    uint32_t slot = 0;
    while (slot < AGES_SDF_MAX_BAKES && ctx->bake_slots[slot]) ++slot;
    if (slot == AGES_SDF_MAX_BAKES) return AGES_SDF_ERR_TOO_LARGE;

    Bake* b = ctx->host.create<Bake>();
    if (!b) return AGES_ERR_OUT_OF_MEMORY;
    ctx->bake_slots[slot] = b;
    const auto fail = [&](ages_result r) {
        bake_free(*ctx, slot);
        return r;
    };

    const bool mostly_two_sided = (s.flags & AGES_SDF_BAKE_TWO_SIDED) || uint64_t(two_sided) * 4u >= triangles.size();
    b->flags = mostly_two_sided ? AGES_SDF_ASSET_MOSTLY_TWO_SIDED : 0u;
    b->meters_per_unit = mpu;
    const ages_result r = ages_sdf_epic_plan_layout(lo, hi, &s, mostly_two_sided ? 1 : 0, &b->layout);
    if (r != AGES_OK) return fail(r);
    uint64_t total = 0;
    for (uint32_t m = 0; m < AGES_SDF_NUM_MIPS; ++m) {
        const int32_t* d = b->layout.mips[m].dims;
        const uint64_t cells = uint64_t(d[0]) * uint64_t(d[1]) * uint64_t(d[2]);
        total += cells;
        if (total > kMaxCells) return fail(AGES_SDF_ERR_TOO_LARGE);
        b->cells[m] = uint32_t(cells);
    }
    b->total_cells = uint32_t(total);
    ages_sdf_epic_sample_directions(b->directions);
    if (!triangle_bvh_build(ctx->host, triangles.data(), triangles.size(), b->bvh)) return fail(AGES_ERR_OUT_OF_MEMORY);
    b->voxels = ctx->host.alloc<uint8_t>(total * AGES_SDF_BRICK_BYTES, AGES_MEM_TEMP);
    b->result = ctx->host.alloc<uint8_t>(total, AGES_MEM_TEMP);
    if (!b->voxels || !b->result) return fail(AGES_ERR_OUT_OF_MEMORY);
    memset(b->result, 0, total);
    out_bake->id = (uint64_t(ctx->bake_generation[slot]) << 32) | (slot + 1u);
    return AGES_OK;
}

ages_result AGES_CALL bake_info(ages_plugin_ctx* ctx, ages_sdf_bake bake, ages_sdf_bake_info* out)
{
    const Bake* b = bake_from(ctx, bake);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (!out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_SDF_BAKE_INFO_VERSION;
    out->total_cells = b->total_cells;
    out->triangle_count = b->bvh.triangles.size();
    out->blob_size_max = sizeof(ages_sdf_asset_header) + AGES_SDF_NUM_MIPS * sizeof(ages_sdf_asset_mip);
    for (uint32_t m = 0; m < AGES_SDF_NUM_MIPS; ++m) {
        for (int a = 0; a < 3; ++a) out->mip_dims[m * 3 + uint32_t(a)] = b->layout.mips[m].dims[a];
        out->mip_cells[m] = b->cells[m];
        out->blob_size_max += align8(uint64_t(b->cells[m]) * 4u) + uint64_t(b->cells[m]) * AGES_SDF_BRICK_BYTES;
    }
    return AGES_OK;
}

ages_result AGES_CALL bake_run(ages_plugin_ctx* ctx, ages_sdf_bake bake, uint32_t first, uint32_t count)
{
    Bake* b = bake_from(ctx, bake);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (first > b->total_cells || count > b->total_cells - first) return AGES_ERR_INVALID_ARG;
    const ages_sdf_epic_geometry geometry{b, closest_cb, first_hit_cb};
    for (uint32_t cell = first; cell < first + count; ++cell) {
        uint32_t local = cell, m = 0;
        while (local >= b->cells[m]) local -= b->cells[m++];
        const int32_t* d = b->layout.mips[m].dims;
        const int32_t brick[3] = {int32_t(local % uint32_t(d[0])), int32_t((local / uint32_t(d[0])) % uint32_t(d[1])),
                                  int32_t(local / uint32_t(d[0]) / uint32_t(d[1]))};
        const int32_t stored = ages_sdf_epic_sample_brick(&b->layout, m, brick, b->directions, &geometry,
                                                          b->voxels + uint64_t(cell) * AGES_SDF_BRICK_BYTES);
        b->result[cell] = stored ? 2 : 1;
    }
    return AGES_OK;
}

ages_result AGES_CALL bake_finish(ages_plugin_ctx* ctx, ages_sdf_bake bake, uint64_t* out_blob_size)
{
    Bake* b = bake_from(ctx, bake);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (!out_blob_size) return AGES_ERR_INVALID_ARG;
    if (b->blob) {
        *out_blob_size = b->blob_size;
        return AGES_OK;
    }
    uint32_t stored[AGES_SDF_NUM_MIPS] = {};
    for (uint32_t m = 0, cell = 0; m < AGES_SDF_NUM_MIPS; ++m) {
        for (uint32_t i = 0; i < b->cells[m]; ++i, ++cell) {
            if (!b->result[cell]) return AGES_SDF_ERR_INCOMPLETE;
            if (b->result[cell] == 2) ++stored[m];
        }
    }

    ages_sdf_asset_mip mips[AGES_SDF_NUM_MIPS] = {};
    uint64_t at = sizeof(ages_sdf_asset_header) + sizeof(mips);
    for (uint32_t m = 0; m < AGES_SDF_NUM_MIPS; ++m) {
        const ages_sdf_epic_mip_layout& l = b->layout.mips[m];
        ages_sdf_asset_mip& mip = mips[m];
        for (int a = 0; a < 3; ++a) {
            mip.dims[a] = l.dims[a];
            mip.volume_to_indirection_scale[a] = l.volume_to_indirection_scale[a];
            mip.volume_to_indirection_add[a] = l.volume_to_indirection_add[a];
        }
        mip.brick_count = stored[m];
        mip.encode_scale = l.encode_scale;
        mip.encode_bias = l.encode_bias;
        mip.indirection_offset = at;
        at += align8(uint64_t(b->cells[m]) * 4u);
        mip.brick_offset = at;
        at += uint64_t(stored[m]) * AGES_SDF_BRICK_BYTES;
    }

    uint8_t* blob = ctx->host.alloc<uint8_t>(at, AGES_MEM_ASSET);
    if (!blob) return AGES_ERR_OUT_OF_MEMORY;
    memset(blob, 0, at);
    for (uint32_t m = 0, cell = 0; m < AGES_SDF_NUM_MIPS; ++m) {
        uint32_t next = 0;
        for (uint32_t i = 0; i < b->cells[m]; ++i, ++cell) {
            uint32_t entry = AGES_SDF_INVALID_BRICK;
            if (b->result[cell] == 2) {
                memcpy(blob + mips[m].brick_offset + uint64_t(next) * AGES_SDF_BRICK_BYTES,
                       b->voxels + uint64_t(cell) * AGES_SDF_BRICK_BYTES, AGES_SDF_BRICK_BYTES);
                entry = next++;
            }
            memcpy(blob + mips[m].indirection_offset + uint64_t(i) * 4u, &entry, 4);
        }
    }
    memcpy(blob + sizeof(ages_sdf_asset_header), mips, sizeof(mips));

    ages_sdf_asset_header h = {};
    h.magic = AGES_SDF_ASSET_MAGIC;
    h.version = AGES_SDF_ASSET_VERSION;
    h.total_size = at;
    h.flags = b->flags;
    h.mip_count = AGES_SDF_NUM_MIPS;
    for (int a = 0; a < 3; ++a) {
        h.bounds_min[a] = b->layout.bounds_min[a];
        h.bounds_max[a] = b->layout.bounds_max[a];
    }
    h.local_to_volume_scale = b->layout.local_to_volume_scale;
    h.meters_per_unit = b->meters_per_unit;
    h.crc32 = crc32(blob + sizeof(h), at - sizeof(h));
    memcpy(blob, &h, sizeof(h));

    b->blob = blob;
    b->blob_size = at;
    *out_blob_size = at;
    return AGES_OK;
}

ages_result AGES_CALL bake_read(ages_plugin_ctx* ctx, ages_sdf_bake bake, const ages_view* out_blob)
{
    const Bake* b = bake_from(ctx, bake);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    if (!b->blob) return AGES_ERR_STATE;
    if (!out_blob || !out_blob->data || out_blob->stride != 1u) return AGES_ERR_INVALID_ARG;
    if (out_blob->count < b->blob_size) return AGES_ERR_BUFFER_TOO_SMALL;
    memcpy(out_blob->data, b->blob, b->blob_size);
    return AGES_OK;
}

ages_result AGES_CALL bake_destroy(ages_plugin_ctx* ctx, ages_sdf_bake bake)
{
    uint32_t slot = 0;
    if (!bake_from(ctx, bake, &slot)) return AGES_ERR_INVALID_HANDLE;
    bake_free(*ctx, slot);
    return AGES_OK;
}

}  // namespace ages::sdf
