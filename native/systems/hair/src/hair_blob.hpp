// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the cooker and the reader of ages_hair_asset.h blobs.
#ifndef AGES_HAIR_BLOB_HPP
#define AGES_HAIR_BLOB_HPP

#include "ages/ages_hair_asset.h"

namespace ages {
namespace hair {

constexpr uint32_t kGroomSections = 5u;
constexpr uint32_t kBindingSections = 5u;

inline uint64_t fnv1a(const void* data, uint64_t size)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint64_t i = 0u; i < size; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

inline uint64_t align16(uint64_t v) { return (v + 15u) & ~(uint64_t)15u; }

} // namespace hair
} // namespace ages

#endif // AGES_HAIR_BLOB_HPP
