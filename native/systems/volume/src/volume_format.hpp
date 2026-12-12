// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Track A: sizes, hashing, half floats, sorting and reading of the cooked "AVOL"
// metadata. Readers copy with memcpy, so the blob needs no alignment.
#ifndef AGES_VOLUME_FORMAT_HPP
#define AGES_VOLUME_FORMAT_HPP

#include "volume_internal.hpp"

namespace ages {
namespace volume {

constexpr uint32_t kTileInterior = AGES_VOLUME_TILE_RES * AGES_VOLUME_TILE_RES * AGES_VOLUME_TILE_RES;
constexpr uint32_t kTileStored = AGES_VOLUME_TILE_STORED * AGES_VOLUME_TILE_STORED * AGES_VOLUME_TILE_STORED;

inline uint32_t format_bytes(int32_t format)
{
    switch (format) {
    case AGES_VOLUME_FORMAT_UNORM8: return 1;
    case AGES_VOLUME_FORMAT_FLOAT16: return 2;
    case AGES_VOLUME_FORMAT_FLOAT32: return 4;
    default: return 0;
    }
}

// NONE has no channels; any other format has 1..4.
inline bool format_valid(int32_t format, uint32_t channels)
{
    if (format == AGES_VOLUME_FORMAT_NONE) return channels == 0;
    return format_bytes(format) != 0 && channels >= 1 && channels <= 4;
}

inline bool semantics_valid(const uint32_t semantic[8], uint32_t channels_a, uint32_t channels_b)
{
    for (uint32_t i = 0; i < AGES_VOLUME_SEMANTIC_COUNT; ++i) {
        if (semantic[i] == 0) continue;
        const uint32_t v = semantic[i] - 1u;
        if (v >= 8u || v % 4u >= (v / 4u ? channels_b : channels_a)) return false;
    }
    return true;
}

// Voxels of one axis at mip m (rounded up).
inline uint32_t mip_voxels(uint32_t voxels, uint32_t mip)
{
    uint32_t v = voxels >> mip;
    if ((v << mip) != voxels) ++v;
    return v ? v : 1u;
}

inline uint32_t mip_pages(uint32_t voxels, uint32_t mip)
{
    return (mip_voxels(voxels, mip) + AGES_VOLUME_TILE_RES - 1u) / AGES_VOLUME_TILE_RES;
}

// For voxels in 1..AGES_VOLUME_MAX_RESOLUTION the result is 1..AGES_VOLUME_MAX_MIPS.
inline uint32_t mip_count_for(const uint32_t voxels[3])
{
    uint32_t count = 1;
    while (mip_pages(voxels[0], count - 1) > 1 || mip_pages(voxels[1], count - 1) > 1 ||
           mip_pages(voxels[2], count - 1) > 1)
        ++count;
    return count;
}

inline uint32_t page_count(const uint32_t voxels[3], uint32_t mip)
{
    return mip_pages(voxels[0], mip) * mip_pages(voxels[1], mip) * mip_pages(voxels[2], mip);
}

constexpr uint64_t kFnv64Basis = 14695981039346656037ull;

inline uint64_t fnv1a64(const void* data, uint64_t size, uint64_t hash = kFnv64Basis)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (uint64_t i = 0; i < size; ++i) {
        hash ^= p[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

// Finite inputs only; values beyond the half range clamp to the largest finite half.
inline uint16_t float_to_half(float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    const uint32_t sign = (u >> 16) & 0x8000u;
    u &= 0x7FFFFFFFu;
    if (u >= 0x477FF000u) return uint16_t(sign | 0x7BFFu);
    if (u < 0x38800000u) { // half subnormal or zero
        if (u < 0x33000000u) return uint16_t(sign);
        const uint32_t shift = 126u - (u >> 23);
        const uint32_t mantissa = (u & 0x7FFFFFu) | 0x800000u;
        return uint16_t(sign | ((mantissa + (1u << (shift - 1u))) >> shift));
    }
    return uint16_t(sign | ((u - 0x38000000u + 0x1000u) >> 13));
}

inline float half_to_float(uint16_t h)
{
    const uint32_t sign = uint32_t(h & 0x8000u) << 16;
    const uint32_t exponent = (h >> 10) & 0x1Fu;
    const uint32_t mantissa = h & 0x3FFu;
    uint32_t u;
    if (exponent == 0) {
        const float f = float(mantissa) * (1.0f / 16777216.0f);
        memcpy(&u, &f, 4);
        u |= sign;
    } else {
        u = sign | ((exponent == 31u ? 255u : exponent + 112u) << 23) | (mantissa << 13);
    }
    float out;
    memcpy(&out, &u, 4);
    return out;
}

// Heapsort: in place, no allocation, same result on every platform for unique keys.
template <class T, class Less>
inline void sort_inplace(T* data, uint32_t count, Less less)
{
    auto sift = [&](uint32_t root, uint32_t end) {
        for (;;) {
            uint32_t child = root * 2u + 1u;
            if (child >= end) return;
            if (child + 1u < end && less(data[child], data[child + 1u])) ++child;
            if (!less(data[root], data[child])) return;
            const T t = data[root];
            data[root] = data[child];
            data[child] = t;
            root = child;
        }
    };
    for (uint32_t i = count / 2u; i-- > 0;) sift(i, count);
    for (uint32_t end = count; end > 1u; --end) {
        const T t = data[0];
        data[0] = data[end - 1u];
        data[end - 1u] = t;
        sift(0, end - 1u);
    }
}

// ---- metadata readers (only on a blob that passed parse_metadata) -----------
inline ages_volume_file_header read_header(const uint8_t* metadata)
{
    ages_volume_file_header h;
    memcpy(&h, metadata, sizeof(h));
    return h;
}

inline ages_volume_file_frame read_frame(const uint8_t* metadata, uint64_t frame_table_offset, uint32_t frame)
{
    ages_volume_file_frame f;
    memcpy(&f, metadata + frame_table_offset + uint64_t(frame) * sizeof(f), sizeof(f));
    return f;
}

inline ages_volume_file_tile read_tile(const uint8_t* metadata, const ages_volume_file_frame& frame, uint32_t tile)
{
    ages_volume_file_tile t;
    memcpy(&t, metadata + frame.tile_table_offset + uint64_t(tile) * sizeof(t), sizeof(t));
    return t;
}

// 0 = empty, else 1 + tile index.
inline uint32_t read_page(const uint8_t* metadata, const ages_volume_file_frame& frame, uint32_t mip, uint32_t page)
{
    uint32_t v;
    memcpy(&v, metadata + frame.page_offset[mip] + uint64_t(page) * 4u, 4);
    return v;
}

// Validates an untrusted blob of `size` bytes and fills `info`.
ages_result parse_metadata(const uint8_t* data, uint64_t size, ages_volume_asset_info* info);

}  // namespace volume
}  // namespace ages

#endif
