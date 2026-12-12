// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The asset registry: cooked blobs registered under host-chosen ids. Blobs are
// validated by Track C (validate_asset / validate_binding).
#include <string.h>

#include "context.hpp"

namespace ages {
namespace cloth {

namespace {

constexpr uint64_t kMaxBlobSize = 1ull << 30;

void free_entry(ages_plugin_ctx& ctx, AssetEntry* e)
{
    if (e->owned) {
        ctx.asset_bytes -= e->size;
        ctx.host.free(e->data);
    }
    ctx.host.destroy(e);
}

}  // namespace

ages_result AGES_CALL api_asset_register(ages_plugin_ctx* ctx, uint64_t asset_id, const void* blob, uint64_t blob_size,
                                         uint32_t flags)
{
    if (!ctx || !blob || (flags & ~AGES_CLOTH_REG_RETAIN)) return AGES_ERR_INVALID_ARG;
    if (blob_size < sizeof(BlobHeader) || blob_size > kMaxBlobSize) return AGES_ERR_CORRUPT_DATA;
    if (ctx->find_asset(asset_id)) return AGES_ERR_STATE;

    AssetEntry* e = ctx->host.create<AssetEntry>();
    if (!e) return AGES_ERR_OUT_OF_MEMORY;
    memset(static_cast<void*>(e), 0, sizeof *e);
    e->id = asset_id;
    e->size = blob_size;
    // The views need 16-byte alignment; an unaligned retained blob is copied.
    if ((flags & AGES_CLOTH_REG_RETAIN) && (reinterpret_cast<uintptr_t>(blob) & 15u) == 0) {
        e->data = static_cast<uint8_t*>(const_cast<void*>(blob));
    } else {
        e->data = static_cast<uint8_t*>(ctx->host.alloc_bytes(blob_size, 16, AGES_MEM_ASSET));
        if (!e->data) {
            ctx->host.destroy(e);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        memcpy(e->data, blob, size_t(blob_size));
        e->owned = 1;
        ctx->asset_bytes += blob_size;
    }

    BlobHeader header;
    memcpy(&header, e->data, sizeof header);
    e->kind = header.kind;
    ages_result r = AGES_ERR_CORRUPT_DATA;
    AssetEntry* base = nullptr;
    if (header.kind == AGES_CLOTH_BLOB_ASSET) {
        r = validate_asset(e->data, blob_size, &e->asset);
    } else if (header.kind == AGES_CLOTH_BLOB_BINDING) {
        r = AGES_CLOTH_ERR_ASSET_MISMATCH;
        for (uint32_t i = 0; i < ctx->assets.size() && !base; ++i) {
            AssetEntry* a = ctx->assets[i];
            if (a->kind == AGES_CLOTH_BLOB_ASSET && a->asset.header->content_hash == header.content_hash) base = a;
        }
        if (base) {
            r = validate_binding(e->data, blob_size, base->asset, &e->binding);
            e->asset_id = base->id;
        }
    }
    if (r == AGES_OK && !ctx->assets.push(e)) r = AGES_ERR_OUT_OF_MEMORY;
    if (r != AGES_OK) {
        free_entry(*ctx, e);
        return r;
    }
    if (base) ++base->users;
    return AGES_OK;
}

ages_result AGES_CALL api_asset_unregister(ages_plugin_ctx* ctx, uint64_t asset_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->assets.size(); ++i) {
        AssetEntry* e = ctx->assets[i];
        if (e->id != asset_id) continue;
        if (e->users) return AGES_ERR_STATE;
        if (e->kind == AGES_CLOTH_BLOB_BINDING) {
            AssetEntry* base = ctx->find_asset(e->asset_id);
            if (base && base->users) --base->users;
        }
        ctx->assets.remove_swap(i);
        free_entry(*ctx, e);
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL api_asset_info(ages_plugin_ctx* ctx, uint64_t asset_id, ages_cloth_asset_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out) || out->version != AGES_CLOTH_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    const AssetEntry* e = ctx->find_asset(asset_id);
    if (!e) return AGES_ERR_NOT_FOUND;
    const uint32_t size = out->size;
    memset(out, 0, sizeof *out);
    out->size = size;
    out->version = AGES_CLOTH_DESC_VERSION;
    out->kind = e->kind;
    if (e->kind == AGES_CLOTH_BLOB_ASSET) {
        const AssetView& a = e->asset;
        out->lod_count = uint32_t(a.lod_count);
        out->bone_count = uint32_t(a.bone_names.count);
        out->reference_bone = a.reference_bone;
        for (int32_t i = 0; i < a.lod_count; ++i) out->vertex_counts[i] = uint32_t(a.lods[i].particle_count);
        out->content_hash = a.header->content_hash;
    } else {
        const BindingView& b = e->binding;
        out->lod_count = 1;
        for (int32_t i = 0; i < b.lod_count; ++i)
            if (b.lods[i].render_vertex_count) {
                out->vertex_counts[0] = uint32_t(b.lods[i].render_vertex_count);
                out->vertex_counts[1] = uint32_t(i);
                break;
            }
        out->content_hash = b.header->content_hash;
        out->asset_hash = b.asset_hash;
    }
    return AGES_OK;
}

ages_result find_binding(ages_plugin_ctx* ctx, uint64_t binding_id, BindingRef* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const AssetEntry* e = ctx->find_asset(binding_id);
    if (!e || e->kind != AGES_CLOTH_BLOB_BINDING) return AGES_ERR_NOT_FOUND;
    out->view = &e->binding;
    out->asset_id = e->asset_id;
    return AGES_OK;
}

}  // namespace cloth
}  // namespace ages
