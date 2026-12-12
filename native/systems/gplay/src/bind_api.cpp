// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The binding table functions. The copy rules are in epic/src/bind.cpp.
#include <string.h>

#include "ages/epic/ages_gplay_defs.h"
#include "src/module.hpp"

namespace ages {
namespace gplay {

ages_result AGES_CALL bind_compat(ages_plugin_ctx* ctx, uint32_t src_type, uint32_t dst_type, uint32_t* out_compat,
                                  uint32_t* out_copy_type)
{
    if (!ctx || !out_compat || !out_copy_type) return AGES_ERR_INVALID_ARG;
    return bind::compat(src_type, dst_type, out_compat, out_copy_type);
}

ages_result AGES_CALL bind_copy_range(ages_plugin_ctx* ctx, uint64_t asset_id, const ages_cview* blocks,
                                      uint32_t begin, uint32_t end)
{
    if (!ctx || !blocks || begin > end) return AGES_ERR_INVALID_ARG;
    const Asset* asset = find_asset(*ctx, asset_id, AGES_GPLAY_BIND_MAGIC);
    if (!asset) return AGES_ERR_NOT_FOUND;
    if (begin == end) return AGES_OK;
    const uint32_t n = asset->bind_batch.block_count;
    if (!blocks->data || blocks->stride < sizeof(ages_gplay_bind_block) || blocks->count < uint64_t(end) * n)
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = begin; i < end; ++i) {
        ages_gplay_bind_block instance[AGES_GPLAY_MAX_BIND_BLOCKS] = {};
        for (uint32_t k = 0; k < n; ++k)
            memcpy(&instance[k],
                   static_cast<const uint8_t*>(blocks->data) + (uint64_t(i) * n + k) * blocks->stride,
                   sizeof(ages_gplay_bind_block));
        bind::run(asset->data(), asset->bind_batch, instance);
    }
    return AGES_OK;
}

}  // namespace gplay
}  // namespace ages
