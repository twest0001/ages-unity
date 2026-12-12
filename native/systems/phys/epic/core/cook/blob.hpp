// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Convex.h, TriangleMeshImplicitObject.h,
//           HeightField.h (serialisation)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// OWN LAYOUT: cooked geometry is one pointer-free block (DESIGN section 4.1):
// a 32-byte header, then a 16-byte-aligned payload whose first struct addresses its
// sections by offset.
#ifndef AGES_PHYS_CORE_BLOB_HPP
#define AGES_PHYS_CORE_BLOB_HPP

#include <string.h>

#include "ages/core/array.hpp"

namespace ages {
namespace phys {
namespace core {

constexpr uint32_t kBlobMagic = 0x4F454750u;       // "PGEO"
constexpr uint32_t kBlobConvex = 0x58564350u;      // "PCVX"
constexpr uint32_t kBlobMesh = 0x48534D50u;        // "PMSH"
constexpr uint32_t kBlobHeightField = 0x44464850u; // "PHFD"
constexpr uint32_t kConvexCookVersion = 1;
constexpr uint32_t kMeshCookVersion = 1;
constexpr uint32_t kHeightFieldCookVersion = 1;
constexpr uint32_t kBlobFlagCentimetres = 1;

struct BlobHeader {
    uint32_t magic;
    uint32_t kind;
    uint32_t cook_version;
    uint32_t flags;
    uint64_t payload_size;
    uint64_t hash;          // FNV-1a-64 of the payload
};
static_assert(sizeof(BlobHeader) == 32, "blob header layout");

inline uint64_t fnv1a64(const void* data, uint64_t size)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint64_t i = 0; i < size; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

// Builds a blob in an Array. Offsets are relative to the payload start.
class BlobBuilder {
public:
    explicit BlobBuilder(ages::Array<uint8_t>& out) : out_(out) {}
    bool begin()
    {
        out_.clear();
        return out_.resize(sizeof(BlobHeader));
    }
    // Zero-filled, 16-byte-aligned room for size bytes; returns its offset, or 0 on
    // failure (offset 0 is the root struct, reserved first).
    bool reserve(uint64_t size, uint32_t& out_offset)
    {
        const uint64_t at = (uint64_t(out_.size()) - sizeof(BlobHeader) + 15) & ~uint64_t(15);
        const uint64_t end = sizeof(BlobHeader) + at + size;
        if (end > 0x7FFF0000u || !out_.resize(uint32_t(end))) return false;
        out_offset = uint32_t(at);
        return true;
    }
    uint8_t* at(uint32_t offset) { return out_.data() + sizeof(BlobHeader) + offset; }
    bool section(const void* data, uint64_t size, uint32_t& out_offset)
    {
        if (!reserve(size, out_offset)) return false;
        if (size) memcpy(at(out_offset), data, size_t(size));
        return true;
    }
    bool finish(uint32_t kind, uint32_t version)
    {
        const uint32_t padded = (out_.size() + 15u) & ~15u;
        if (!out_.resize(padded)) return false;
        BlobHeader h = {};
        h.magic = kBlobMagic;
        h.kind = kind;
        h.cook_version = version;
        h.flags = kBlobFlagCentimetres;
        h.payload_size = padded - sizeof(BlobHeader);
        h.hash = fnv1a64(out_.data() + sizeof(BlobHeader), h.payload_size);
        memcpy(out_.data(), &h, sizeof h);
        return true;
    }

private:
    ages::Array<uint8_t>& out_;
};

}  // namespace core
}  // namespace phys
}  // namespace ages

#endif
