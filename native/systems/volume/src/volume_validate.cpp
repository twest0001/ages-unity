// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Track C: shared argument checks.
#include <math.h>

#include "volume_internal.hpp"

namespace ages {
namespace volume {

bool is_finite(const float* values, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i)
        if (!isfinite(values[i])) return false;
    return true;
}

bool is_finite(const double* values, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i)
        if (!isfinite(values[i])) return false;
    return true;
}

// `dst` holds the defaults; the caller's block overlays the part it knows.
ages_result copy_block(void* dst, uint32_t dst_size, const void* src, uint32_t min_size, uint32_t version)
{
    if (!src) return AGES_ERR_INVALID_ARG;
    uint32_t head[2];
    memcpy(head, src, sizeof(head));
    if (head[0] < min_size) return AGES_ERR_INVALID_ARG;
    if (head[1] == 0 || head[1] > version) return AGES_ERR_VERSION;
    memcpy(dst, src, head[0] < dst_size ? head[0] : dst_size);
    head[0] = dst_size;
    head[1] = version;
    memcpy(dst, head, sizeof(head));
    return AGES_OK;
}

ages_result world_get(Context& c, ages_volume_world id, World** out)
{
    if (!c.world_ids.valid(id.id)) return AGES_ERR_INVALID_HANDLE;
    *out = c.worlds[HandlePool::index(id.id)];
    return AGES_OK;
}

}  // namespace volume
}  // namespace ages
