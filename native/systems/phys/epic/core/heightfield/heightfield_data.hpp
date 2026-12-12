// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/HeightField.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: FHeightField's quantised samples, cell materials and min/max bounds as one
// pointer-free block. The grid is X = column, Y = row, Z = height; shape-local
// space is origin + axis_x * X + axis_y * Y + axis_z * Z, a proper rotation.
#ifndef AGES_PHYS_CORE_HEIGHTFIELD_DATA_HPP
#define AGES_PHYS_CORE_HEIGHTFIELD_DATA_HPP

#include "ages/phys/math.hpp"

namespace ages {
namespace phys {

constexpr uint32_t kHeightFieldCullBackfaces = 2;
constexpr uint8_t kHeightFieldHole = 255;
constexpr uint32_t kHeightFieldMaxLevels = 14;   // 8192 cells per side

struct HeightRange {
    uint16_t min, max;
};

struct HeightFieldData {
    uint32_t cols;                   // samples along grid X
    uint32_t rows;                   // samples along grid Y
    uint32_t flags;
    uint32_t level_count;            // min/max levels 1..level_count
    Real col_spacing, row_spacing;
    Real height_min, height_scale;   // height = min + sample * scale
    Vec3 origin, axis_x, axis_y, axis_z;
    AABB3 bounds;                    // shape-local
    uint32_t heights_offset;         // uint16_t[rows * cols]
    uint32_t materials_offset;       // uint8_t[(rows-1) * (cols-1)], 0 if none
    uint32_t level_offset[kHeightFieldMaxLevels];   // HeightRange per 2^level block of cells

    const uint8_t* at(uint32_t offset) const { return reinterpret_cast<const uint8_t*>(this) + offset; }
    const uint16_t* heights() const { return reinterpret_cast<const uint16_t*>(at(heights_offset)); }
    const uint8_t* materials() const { return materials_offset ? at(materials_offset) : nullptr; }
    const HeightRange* level(uint32_t l) const { return reinterpret_cast<const HeightRange*>(at(level_offset[l - 1])); }
    Real height(uint32_t x, uint32_t y) const { return height_min + height_scale * heights()[y * cols + x]; }
    // Blocks of 2^l cells along one side with n cells.
    static uint32_t blocks(uint32_t cells, uint32_t l) { return (cells + (1u << l) - 1) >> l; }
    Vec3 to_local(const Vec3& grid) const { return origin + axis_x * grid.x + axis_y * grid.y + axis_z * grid.z; }
    Vec3 to_grid(const Vec3& local) const
    {
        const Vec3 d = local - origin;
        return Vec3(Vec3::dot(d, axis_x), Vec3::dot(d, axis_y), Vec3::dot(d, axis_z));
    }
};

}  // namespace phys
}  // namespace ages

#endif
