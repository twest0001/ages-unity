// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The asset blob (ages_sdf.h): validation of untrusted input.
#include "sdf_core.hpp"

namespace ages::sdf {
namespace {

bool range_ok(uint64_t offset, uint64_t bytes, uint64_t begin, uint64_t size)
{
    return (offset & 7u) == 0 && offset >= begin && offset <= size && bytes <= size - offset;
}

}  // namespace

ages_result asset_validate(const void* blob, uint64_t size)
{
    const uint64_t fixed = sizeof(ages_sdf_asset_header) + AGES_SDF_NUM_MIPS * sizeof(ages_sdf_asset_mip);
    if (!blob || size < fixed) return AGES_ERR_CORRUPT_DATA;
    const uint8_t* bytes = static_cast<const uint8_t*>(blob);
    const ages_sdf_asset_header& h = *reinterpret_cast<const ages_sdf_asset_header*>(bytes);
    if (h.magic != AGES_SDF_ASSET_MAGIC) return AGES_ERR_CORRUPT_DATA;
    if (h.version != AGES_SDF_ASSET_VERSION) return AGES_ERR_VERSION;
    if (h.total_size != size || h.mip_count != AGES_SDF_NUM_MIPS) return AGES_ERR_CORRUPT_DATA;
    if (crc32(bytes + sizeof(h), size - sizeof(h)) != h.crc32) return AGES_ERR_CORRUPT_DATA;
    if (!finite(h.local_to_volume_scale) || !(h.local_to_volume_scale > 0.0f)) return AGES_ERR_CORRUPT_DATA;
    for (int a = 0; a < 3; ++a) {
        if (!finite(h.bounds_min[a]) || !finite(h.bounds_max[a]) || !(h.bounds_max[a] > h.bounds_min[a]))
            return AGES_ERR_CORRUPT_DATA;
    }

    const ages_sdf_asset_mip* mips = reinterpret_cast<const ages_sdf_asset_mip*>(bytes + sizeof(h));
    for (uint32_t m = 0; m < AGES_SDF_NUM_MIPS; ++m) {
        const ages_sdf_asset_mip& mip = mips[m];
        uint64_t cells = 1;
        for (int a = 0; a < 3; ++a) {
            if (mip.dims[a] < 1 || mip.dims[a] > int32_t(AGES_SDF_MAX_INDIRECTION)) return AGES_ERR_CORRUPT_DATA;
            if (!finite(mip.volume_to_indirection_scale[a]) || !finite(mip.volume_to_indirection_add[a]))
                return AGES_ERR_CORRUPT_DATA;
            cells *= uint32_t(mip.dims[a]);
        }
        if (!finite(mip.encode_scale) || !finite(mip.encode_bias) || mip.brick_count > cells) return AGES_ERR_CORRUPT_DATA;
        if (!range_ok(mip.indirection_offset, cells * 4u, fixed, size)) return AGES_ERR_CORRUPT_DATA;
        if (!range_ok(mip.brick_offset, uint64_t(mip.brick_count) * AGES_SDF_BRICK_BYTES, fixed, size))
            return AGES_ERR_CORRUPT_DATA;
        const uint32_t* indirection = reinterpret_cast<const uint32_t*>(bytes + mip.indirection_offset);
        for (uint64_t i = 0; i < cells; ++i) {
            if (indirection[i] != AGES_SDF_INVALID_BRICK && indirection[i] >= mip.brick_count)
                return AGES_ERR_CORRUPT_DATA;
        }
    }
    return AGES_OK;
}

ages_sdf_epic_field asset_field(const Mesh& mesh, uint32_t mip)
{
    const ages_sdf_asset_mip& m = mesh.mips[mip];
    return ages_sdf_epic_field{&m, reinterpret_cast<const uint32_t*>(mesh.blob + m.indirection_offset),
                               mesh.blob + m.brick_offset};
}

}  // namespace ages::sdf
