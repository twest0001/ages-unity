// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The cooked tile container (ages_nav_asset_header). The blob is untrusted and
// may be unaligned, so every struct is copied out before it is read.
#include <string.h>

#include "nav_internal.hpp"

namespace ages {
namespace nav {

namespace {
constexpr uint32_t kMaxAssetTiles = 1u << 20;
}

ages_nav_asset_tile asset_tile(const AssetView& view, uint32_t i)
{
    ages_nav_asset_tile t;
    memcpy(&t, view.blob + sizeof(ages_nav_asset_header) + uint64_t(i) * sizeof(t), sizeof(t));
    return t;
}

ages_result open_asset(const void* blob, uint64_t blob_size, AssetView* out)
{
    if (!blob || !out) return AGES_ERR_INVALID_ARG;
    if (blob_size < sizeof(ages_nav_asset_header)) return AGES_ERR_CORRUPT_DATA;
    ages_nav_asset_header h;
    memcpy(&h, blob, sizeof(h));
    if (h.magic != AGES_NAV_ASSET_MAGIC) return AGES_ERR_CORRUPT_DATA;
    if (h.version != AGES_NAV_ASSET_VERSION) return AGES_ERR_VERSION;
    if (h.total_size != blob_size || h.tile_count > kMaxAssetTiles || h.flags != 0) return AGES_ERR_CORRUPT_DATA;
    if (h.settings.size != sizeof(h.settings) || check_settings(&h.settings) != AGES_OK ||
        h.settings_hash != settings_hash(h.settings) || !finite(h.origin))
        return AGES_ERR_CORRUPT_DATA;

    const uint64_t table_end = sizeof(h) + uint64_t(h.tile_count) * sizeof(ages_nav_asset_tile);
    if (table_end > blob_size) return AGES_ERR_CORRUPT_DATA;
    const uint8_t* bytes = static_cast<const uint8_t*>(blob);
    if (crc32(bytes + sizeof(h), blob_size - sizeof(h)) != h.crc32) return AGES_ERR_CORRUPT_DATA;

    const AssetView view = {h, bytes};
    // Tile data is in table order without overlap, and 8-byte aligned.
    uint64_t next = table_end;
    for (uint32_t i = 0; i < h.tile_count; ++i) {
        const ages_nav_asset_tile t = asset_tile(view, i);
        if (t.offset % 8 != 0 || t.offset < next || t.offset > blob_size || t.size == 0 ||
            t.size > blob_size - t.offset || t.size > 0x7FFFFFFFu || t.coord._pad0 != 0 || t.coord.layer != 0)
            return AGES_ERR_CORRUPT_DATA;
        next = t.offset + t.size;
    }
    *out = view;
    return AGES_OK;
}

}  // namespace nav
}  // namespace ages
