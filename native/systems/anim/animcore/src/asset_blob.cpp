// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "ages/animcore/asset_blob.hpp"

#include <string.h>

namespace ages {
namespace anim {

uint64_t fnv1a64(const void* data, uint64_t size, uint64_t seed)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = seed;
    for (uint64_t i = 0; i < size; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

AssetBuilder::AssetBuilder(Host host) : buf_(host, AGES_MEM_TEMP)
{
    if (!buf_.resize(sizeof(ages_asset_header))) error_ = AGES_ERR_OUT_OF_MEMORY;
}

uint32_t AssetBuilder::append(const void* data, uint64_t size, uint32_t align)
{
    if (error_ != AGES_OK) return 0;
    if (align == 0 || align > kAssetAlign || (align & (align - 1)) != 0) {
        error_ = AGES_ERR_INVALID_ARG;
        return 0;
    }
    const uint64_t at = (uint64_t(buf_.size()) + align - 1) & ~uint64_t(align - 1);
    if (size > kMaxAssetSize || at + size > kMaxAssetSize || !buf_.resize(uint32_t(at + size))) {
        error_ = AGES_ERR_OUT_OF_MEMORY;
        return 0;
    }
    if (data && size) memcpy(buf_.data() + at, data, size_t(size));
    return uint32_t(at);
}

ages_result AssetBuilder::finish(uint32_t magic, uint32_t version, const ages_writer* out)
{
    if (!out || !out->write) return AGES_ERR_INVALID_ARG;
    append(nullptr, 0, kAssetAlign);
    if (error_ != AGES_OK) return error_;
    ages_asset_header header = {};
    header.magic = magic;
    header.version = version;
    header.total_size = buf_.size();
    header.content_hash = fnv1a64(buf_.data() + sizeof header, buf_.size() - sizeof header);
    memcpy(buf_.data(), &header, sizeof header);
    return out->write(out->user, buf_.data(), buf_.size());
}

ages_result asset_check(const void* blob, uint64_t size, uint32_t magic, uint32_t version)
{
    if (!blob || reinterpret_cast<uintptr_t>(blob) % kAssetAlign != 0 || size < sizeof(ages_asset_header) ||
        size > kMaxAssetSize)
        return AGES_ERR_CORRUPT_DATA;
    ages_asset_header header;
    memcpy(&header, blob, sizeof header);
    if (header.magic != magic) return AGES_ERR_CORRUPT_DATA;
    if (header.version != version) return AGES_ERR_VERSION;
    if (header.total_size != size || header.flags != 0 || header._pad0 != 0 ||
        header.content_hash != fnv1a64(static_cast<const uint8_t*>(blob) + sizeof header, size - sizeof header))
        return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

}  // namespace anim
}  // namespace ages
