// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Writing and checking asset blobs: ages_asset_header + payload, little-endian,
// sections aligned to 16 bytes, offsets (from the blob start) instead of
// pointers. For every kind, including the ones retarget and motion define.
// (State blobs are different: use ages/core/blob.hpp for those.)
#ifndef AGES_ANIMCORE_ASSET_BLOB_HPP
#define AGES_ANIMCORE_ASSET_BLOB_HPP

#include <stdint.h>

#include "ages/ages_anim_types.h"
#include "ages/core/array.hpp"

namespace ages {
namespace anim {

constexpr uint32_t kAssetAlign = 16;
constexpr uint64_t kMaxAssetSize = 0x7FFF0000u;

uint64_t fnv1a64(const void* data, uint64_t size, uint64_t seed = 14695981039346656037ull);

// Builds a blob in memory. Errors are sticky; check finish().
// Structs written into a blob must have no padding bytes left uninitialised.
class AssetBuilder {
public:
    explicit AssetBuilder(Host host);

    // Appends `size` bytes (zeros if data is null) at the next multiple of
    // `align` (a power of two, <= 16) and returns their offset from the blob
    // start; 0 on failure.
    uint32_t append(const void* data, uint64_t size, uint32_t align = kAssetAlign);
    template <class T>
    uint32_t append_array(const T* data, uint32_t count)
    {
        return append(data, uint64_t(count) * sizeof(T), kAssetAlign);
    }
    // Pointer to already-appended bytes, to patch a fixed header struct. Invalid
    // after the next append.
    void* at(uint32_t offset) { return buf_.data() + offset; }
    bool ok() const { return error_ == AGES_OK; }
    // Fills the ages_asset_header and writes the whole blob in one call.
    ages_result finish(uint32_t magic, uint32_t version, const ages_writer* out);

private:
    Array<uint8_t> buf_;
    ages_result error_ = AGES_OK;
};

// Checks the header of an untrusted blob: pointer alignment (16), magic, size,
// flags and content hash (CORRUPT_DATA), and version (VERSION).
ages_result asset_check(const void* blob, uint64_t size, uint32_t magic, uint32_t version);

// `count` elements of T at `offset` of a blob of `size` bytes, or null if they
// are out of bounds or misaligned. count 0 is valid for any in-bounds offset.
template <class T>
inline const T* asset_array(const void* blob, uint64_t size, uint64_t offset, uint64_t count)
{
    if (offset > size || offset % alignof(T) != 0) return nullptr;
    if (count > (size - offset) / sizeof(T)) return nullptr;
    return reinterpret_cast<const T*>(static_cast<const uint8_t*>(blob) + offset);
}

}  // namespace anim
}  // namespace ages

#endif
