// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/PropertyBindingUtils/Source/PropertyBindingUtils/Private/
//           PropertyBindingTypes.cpp (GetPropertyCompatibility), PropertyBindingBindingCollection.cpp
//           (ResolveCopyType, PerformCopy); Public/PropertyBindingPath.h (EPropertyCopyType)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include <string.h>

#include "ages/epic/ages_gplay_defs.h"
#include "src/iface_bind.hpp"

namespace ages {
namespace gplay {
namespace bind {
namespace {

constexpr uint32_t kMaxCopies = 1u << 20;
constexpr uint32_t kMaxPlainSize = 1u << 20;

// Bytes read and written by a promotion or a bool copy; false for any other type.
bool fixed_sizes(uint32_t type, uint32_t* src, uint32_t* dst)
{
    switch (type) {
    case AGES_GPLAY_COPY_BOOL:
    case AGES_GPLAY_COPY_BOOL_TO_BYTE: *src = 1, *dst = 1; return true;
    case AGES_GPLAY_COPY_BOOL_TO_INT32:
    case AGES_GPLAY_COPY_BOOL_TO_UINT32:
    case AGES_GPLAY_COPY_BOOL_TO_FLOAT:
    case AGES_GPLAY_COPY_BYTE_TO_INT32:
    case AGES_GPLAY_COPY_BYTE_TO_UINT32:
    case AGES_GPLAY_COPY_BYTE_TO_FLOAT: *src = 1, *dst = 4; return true;
    case AGES_GPLAY_COPY_BOOL_TO_INT64:
    case AGES_GPLAY_COPY_BOOL_TO_DOUBLE:
    case AGES_GPLAY_COPY_BYTE_TO_INT64:
    case AGES_GPLAY_COPY_BYTE_TO_DOUBLE: *src = 1, *dst = 8; return true;
    case AGES_GPLAY_COPY_INT32_TO_FLOAT:
    case AGES_GPLAY_COPY_UINT32_TO_FLOAT:
    case AGES_GPLAY_COPY_FLOAT_TO_INT32: *src = 4, *dst = 4; return true;
    case AGES_GPLAY_COPY_INT32_TO_INT64:
    case AGES_GPLAY_COPY_INT32_TO_DOUBLE:
    case AGES_GPLAY_COPY_UINT32_TO_INT64:
    case AGES_GPLAY_COPY_UINT32_TO_DOUBLE:
    case AGES_GPLAY_COPY_FLOAT_TO_INT64:
    case AGES_GPLAY_COPY_FLOAT_TO_DOUBLE: *src = 4, *dst = 8; return true;
    case AGES_GPLAY_COPY_DOUBLE_TO_INT32:
    case AGES_GPLAY_COPY_DOUBLE_TO_FLOAT: *src = 8, *dst = 4; return true;
    case AGES_GPLAY_COPY_DOUBLE_TO_INT64: *src = 8, *dst = 8; return true;
    default: return false;
    }
}

// The original converts with a C cast, undefined for NaN and out of range
// values; here those saturate and NaN gives 0.
int32_t to_int32(double v)
{
    if (v != v) return 0;
    if (v >= 2147483648.0) return INT32_MAX;
    if (v <= -2147483648.0) return INT32_MIN;
    return int32_t(v);
}

int64_t to_int64(double v)
{
    if (v != v) return 0;
    if (v >= 9223372036854775808.0) return INT64_MAX;
    if (v <= -9223372036854775808.0) return INT64_MIN;
    return int64_t(v);
}

template <class T>
T read(const uint8_t* p)
{
    T v;
    memcpy(&v, p, sizeof(T));
    return v;
}

template <class T>
void write(uint8_t* p, T v)
{
    memcpy(p, &v, sizeof(T));
}

void convert(uint32_t type, const uint8_t* s, uint8_t* d)
{
    switch (type) {
    case AGES_GPLAY_COPY_BOOL:
    case AGES_GPLAY_COPY_BOOL_TO_BYTE: write<uint8_t>(d, *s != 0); break;
    case AGES_GPLAY_COPY_BOOL_TO_INT32: write<int32_t>(d, *s != 0); break;
    case AGES_GPLAY_COPY_BOOL_TO_UINT32: write<uint32_t>(d, *s != 0); break;
    case AGES_GPLAY_COPY_BOOL_TO_INT64: write<int64_t>(d, *s != 0); break;
    case AGES_GPLAY_COPY_BOOL_TO_FLOAT: write<float>(d, *s != 0 ? 1.0f : 0.0f); break;
    case AGES_GPLAY_COPY_BOOL_TO_DOUBLE: write<double>(d, *s != 0 ? 1.0 : 0.0); break;
    case AGES_GPLAY_COPY_BYTE_TO_INT32: write<int32_t>(d, *s); break;
    case AGES_GPLAY_COPY_BYTE_TO_UINT32: write<uint32_t>(d, *s); break;
    case AGES_GPLAY_COPY_BYTE_TO_INT64: write<int64_t>(d, *s); break;
    case AGES_GPLAY_COPY_BYTE_TO_FLOAT: write<float>(d, float(*s)); break;
    case AGES_GPLAY_COPY_BYTE_TO_DOUBLE: write<double>(d, double(*s)); break;
    case AGES_GPLAY_COPY_INT32_TO_INT64: write<int64_t>(d, read<int32_t>(s)); break;
    case AGES_GPLAY_COPY_INT32_TO_FLOAT: write<float>(d, float(read<int32_t>(s))); break;
    case AGES_GPLAY_COPY_INT32_TO_DOUBLE: write<double>(d, double(read<int32_t>(s))); break;
    case AGES_GPLAY_COPY_UINT32_TO_INT64: write<int64_t>(d, read<uint32_t>(s)); break;
    case AGES_GPLAY_COPY_UINT32_TO_FLOAT: write<float>(d, float(read<uint32_t>(s))); break;
    case AGES_GPLAY_COPY_UINT32_TO_DOUBLE: write<double>(d, double(read<uint32_t>(s))); break;
    case AGES_GPLAY_COPY_FLOAT_TO_INT32: write<int32_t>(d, to_int32(read<float>(s))); break;
    case AGES_GPLAY_COPY_FLOAT_TO_INT64: write<int64_t>(d, to_int64(read<float>(s))); break;
    case AGES_GPLAY_COPY_FLOAT_TO_DOUBLE: write<double>(d, double(read<float>(s))); break;
    case AGES_GPLAY_COPY_DOUBLE_TO_INT32: write<int32_t>(d, to_int32(read<double>(s))); break;
    case AGES_GPLAY_COPY_DOUBLE_TO_INT64: write<int64_t>(d, to_int64(read<double>(s))); break;
    case AGES_GPLAY_COPY_DOUBLE_TO_FLOAT: write<float>(d, float(read<double>(s))); break;
    default: break;
    }
}

}  // namespace

ages_result parse(const uint8_t* blob, uint64_t size, Batch* out)
{
    ages_gplay_bind_header h;
    if (size < sizeof(h)) return AGES_ERR_CORRUPT_DATA;
    memcpy(&h, blob, sizeof(h));
    if (h.magic != AGES_GPLAY_BIND_MAGIC) return AGES_ERR_CORRUPT_DATA;
    if (h.version != AGES_GPLAY_ASSET_VERSION) return AGES_ERR_VERSION;
    if (h.copy_count > kMaxCopies || h.block_count == 0 || h.block_count > AGES_GPLAY_MAX_BIND_BLOCKS || h.flags != 0)
        return AGES_ERR_CORRUPT_DATA;
    const uint64_t total = sizeof(h) + uint64_t(h.copy_count) * sizeof(ages_gplay_bind_copy_def);
    if (h.total_size != total || size != total) return AGES_ERR_CORRUPT_DATA;
    const ages_gplay_bind_copy_def* copies = reinterpret_cast<const ages_gplay_bind_copy_def*>(blob + sizeof(h));
    for (uint32_t i = 0; i < h.copy_count; ++i) {
        const ages_gplay_bind_copy_def& c = copies[i];
        if (c.src_block >= h.block_count || c.dst_block >= h.block_count) return AGES_ERR_CORRUPT_DATA;
        uint32_t src, dst;
        if (c.copy_type == AGES_GPLAY_COPY_PLAIN) {
            if (c.size == 0 || c.size > kMaxPlainSize) return AGES_ERR_CORRUPT_DATA;
        } else if (!fixed_sizes(c.copy_type, &src, &dst) || c.size != 0) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    out->copy_count = h.copy_count;
    out->block_count = h.block_count;
    return AGES_OK;
}

ages_result compat(uint32_t src_type, uint32_t dst_type, uint32_t* out_compat, uint32_t* out_copy_type)
{
    if (src_type < AGES_GPLAY_BIND_TYPE_BOOL || src_type > AGES_GPLAY_BIND_TYPE_PLAIN
        || dst_type < AGES_GPLAY_BIND_TYPE_BOOL || dst_type > AGES_GPLAY_BIND_TYPE_PLAIN)
        return AGES_ERR_INVALID_ARG;
    if (src_type == dst_type) {
        *out_compat = AGES_GPLAY_BIND_COMPATIBLE;
        *out_copy_type = src_type == AGES_GPLAY_BIND_TYPE_BOOL ? AGES_GPLAY_COPY_BOOL : AGES_GPLAY_COPY_PLAIN;
        return AGES_OK;
    }
    // [source][destination]: the copy type, 0 where there is no promotion.
    // Order: bool, byte, int32, uint32, int64, float, double, plain.
    static const uint8_t kPromotions[8][8] = {
        {0, AGES_GPLAY_COPY_BOOL_TO_BYTE, AGES_GPLAY_COPY_BOOL_TO_INT32, AGES_GPLAY_COPY_BOOL_TO_UINT32,
         AGES_GPLAY_COPY_BOOL_TO_INT64, AGES_GPLAY_COPY_BOOL_TO_FLOAT, AGES_GPLAY_COPY_BOOL_TO_DOUBLE, 0},
        {0, 0, AGES_GPLAY_COPY_BYTE_TO_INT32, AGES_GPLAY_COPY_BYTE_TO_UINT32, AGES_GPLAY_COPY_BYTE_TO_INT64,
         AGES_GPLAY_COPY_BYTE_TO_FLOAT, AGES_GPLAY_COPY_BYTE_TO_DOUBLE, 0},
        {0, 0, 0, 0, AGES_GPLAY_COPY_INT32_TO_INT64, AGES_GPLAY_COPY_INT32_TO_FLOAT,
         AGES_GPLAY_COPY_INT32_TO_DOUBLE, 0},
        {0, 0, 0, 0, AGES_GPLAY_COPY_UINT32_TO_INT64, AGES_GPLAY_COPY_UINT32_TO_FLOAT,
         AGES_GPLAY_COPY_UINT32_TO_DOUBLE, 0},
        {0, 0, 0, 0, 0, 0, 0, 0},
        {0, 0, AGES_GPLAY_COPY_FLOAT_TO_INT32, 0, AGES_GPLAY_COPY_FLOAT_TO_INT64, 0,
         AGES_GPLAY_COPY_FLOAT_TO_DOUBLE, 0},
        {0, 0, AGES_GPLAY_COPY_DOUBLE_TO_INT32, 0, AGES_GPLAY_COPY_DOUBLE_TO_INT64, AGES_GPLAY_COPY_DOUBLE_TO_FLOAT,
         0, 0},
        {0, 0, 0, 0, 0, 0, 0, 0},
    };
    const uint32_t type = kPromotions[src_type - 1u][dst_type - 1u];
    *out_compat = type ? AGES_GPLAY_BIND_PROMOTABLE : AGES_GPLAY_BIND_INCOMPATIBLE;
    *out_copy_type = type;
    return AGES_OK;
}

void run(const uint8_t* blob, const Batch& batch, const ages_gplay_bind_block* blocks)
{
    const ages_gplay_bind_copy_def* copies =
        reinterpret_cast<const ages_gplay_bind_copy_def*>(blob + sizeof(ages_gplay_bind_header));
    for (uint32_t i = 0; i < batch.copy_count; ++i) {
        const ages_gplay_bind_copy_def& c = copies[i];
        uint32_t src = c.size, dst = c.size;
        if (c.copy_type != AGES_GPLAY_COPY_PLAIN && !fixed_sizes(c.copy_type, &src, &dst)) continue;
        const ages_gplay_bind_block& from = blocks[c.src_block];
        const ages_gplay_bind_block& to = blocks[c.dst_block];
        // Outside a block: skipped, as the original skips an unresolved path.
        if (!from.data || !to.data || uint64_t(c.src_offset) + src > from.size
            || uint64_t(c.dst_offset) + dst > to.size)
            continue;
        const uint8_t* s = static_cast<const uint8_t*>(from.data) + c.src_offset;
        uint8_t* d = static_cast<uint8_t*>(to.data) + c.dst_offset;
        if (c.copy_type == AGES_GPLAY_COPY_PLAIN)
            memmove(d, s, src);
        else
            convert(c.copy_type, s, d);
    }
}

}  // namespace bind
}  // namespace gplay
}  // namespace ages
