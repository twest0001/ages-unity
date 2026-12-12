// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/HeightField.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: samples are quantised to uint16 as in 5.9; the host's forward / right / up
// become the grid-to-shape rotation, with the columns mirrored when needed so that
// the rotation is proper and triangle fronts keep facing up.

#include "../heightfield/heightfield_data.hpp"
#include "systems/phys/common/dmath64.hpp"
#include "blob.hpp"
#include "cook.hpp"

namespace ages {
namespace phys {
namespace {

constexpr uint32_t kFlagCullBackfaces = 4;   // AGES_PHYS_COOK_CULL_BACKFACE_QUERIES

bool unit_axis(const Vec3& v) { return dm::abs(v.size_squared() - 1) < Real(1e-4); }

}  // namespace

ages_result cook_heightfield(const ages_host_api* api, const HeightFieldCookInput& in, ages::Array<uint8_t>& out_blob)
{
    if (!api || !in.heights || in.rows < 2 || in.cols < 2 || in.rows > 8193u || in.cols > 8193u ||
        !(in.row_spacing > 0 && in.row_spacing < Real(1e8)) || !(in.col_spacing > 0 && in.col_spacing < Real(1e8)) ||
        !unit_axis(in.forward) || !unit_axis(in.right) || !unit_axis(in.up)) {
        return AGES_ERR_INVALID_ARG;
    }
    const uint32_t samples = in.rows * in.cols;
    float lo = in.heights[0], hi = in.heights[0];
    for (uint32_t i = 0; i < samples; ++i) {
        const float h = in.heights[i];
        if (!(__builtin_fabsf(h) <= 1e8f)) return AGES_ERR_INVALID_ARG;
        if (h < lo) lo = h;
        if (h > hi) hi = h;
    }

    HeightFieldData data;
    memset(static_cast<void*>(&data), 0, sizeof data);
    data.cols = in.cols;
    data.rows = in.rows;
    data.flags = (in.flags & kFlagCullBackfaces) ? kHeightFieldCullBackfaces : 0u;
    data.col_spacing = in.col_spacing;
    data.row_spacing = in.row_spacing;
    data.height_min = lo;
    data.height_scale = hi > lo ? (Real(hi) - Real(lo)) / 65535 : Real(1);

    const bool mirror = Vec3::dot(in.right, Vec3::cross(in.forward, in.up)) < 0;
    data.axis_x = mirror ? -in.right : in.right;
    data.axis_y = in.forward;
    data.axis_z = in.up;
    data.origin = mirror ? in.right * (Real(in.cols - 1) * in.col_spacing) : Vec3();
    data.bounds = AABB3::empty_aabb();
    data.bounds.grow_to_include(data.to_local(Vec3(0, 0, lo)));
    data.bounds.grow_to_include(
        data.to_local(Vec3(Real(in.cols - 1) * in.col_spacing, Real(in.rows - 1) * in.row_spacing, hi)));

    const uint32_t cx = in.cols - 1, cy = in.rows - 1;
    uint32_t levels = 0;
    while (levels < kHeightFieldMaxLevels &&
           (HeightFieldData::blocks(cx, levels) > 1 || HeightFieldData::blocks(cy, levels) > 1)) {
        ++levels;
    }
    data.level_count = levels;

    core::BlobBuilder blob(out_blob);
    uint32_t root = 0;
    bool ok = blob.begin() && blob.reserve(sizeof data, root);
    ok = ok && blob.reserve(uint64_t(samples) * 2, data.heights_offset);
    if (ok) {
        uint16_t* out = reinterpret_cast<uint16_t*>(blob.at(data.heights_offset));
        for (uint32_t r = 0; r < in.rows; ++r) {
            for (uint32_t c = 0; c < in.cols; ++c) {
                const Real h = in.heights[r * in.cols + (mirror ? in.cols - 1 - c : c)];
                Real q = (h - data.height_min) / data.height_scale + Real(0.5);
                q = q < 0 ? 0 : (q > 65535 ? 65535 : q);
                out[r * in.cols + c] = uint16_t(q);
            }
        }
    }
    if (in.cell_materials) {
        ok = ok && blob.reserve(uint64_t(cx) * cy, data.materials_offset);
        for (uint32_t r = 0; ok && r < cy; ++r) {
            for (uint32_t c = 0; c < cx; ++c) {
                blob.at(data.materials_offset)[r * cx + c] = in.cell_materials[r * cx + (mirror ? cx - 1 - c : c)];
            }
        }
    }
    for (uint32_t l = 1; ok && l <= levels; ++l) {
        const uint32_t bx = HeightFieldData::blocks(cx, l), by = HeightFieldData::blocks(cy, l);
        ok = blob.reserve(uint64_t(bx) * by * sizeof(HeightRange), data.level_offset[l - 1]);
        if (!ok) break;
        // Level 1 reads the samples; the rest read the level below.
        HeightRange* out = reinterpret_cast<HeightRange*>(blob.at(data.level_offset[l - 1]));
        const uint16_t* heights = reinterpret_cast<const uint16_t*>(blob.at(data.heights_offset));
        for (uint32_t y = 0; y < by; ++y) {
            for (uint32_t x = 0; x < bx; ++x) {
                HeightRange range = {65535, 0};
                if (l == 1) {
                    for (uint32_t r = 2 * y; r <= 2 * y + 2 && r < in.rows; ++r) {
                        for (uint32_t c = 2 * x; c <= 2 * x + 2 && c < in.cols; ++c) {
                            const uint16_t h = heights[r * in.cols + c];
                            if (h < range.min) range.min = h;
                            if (h > range.max) range.max = h;
                        }
                    }
                } else {
                    const HeightRange* below = reinterpret_cast<const HeightRange*>(blob.at(data.level_offset[l - 2]));
                    const uint32_t wx = HeightFieldData::blocks(cx, l - 1), wy = HeightFieldData::blocks(cy, l - 1);
                    for (uint32_t r = 2 * y; r <= 2 * y + 1 && r < wy; ++r) {
                        for (uint32_t c = 2 * x; c <= 2 * x + 1 && c < wx; ++c) {
                            const HeightRange b = below[r * wx + c];
                            if (b.min < range.min) range.min = b.min;
                            if (b.max > range.max) range.max = b.max;
                        }
                    }
                }
                out[y * bx + x] = range;
            }
        }
    }
    if (ok) memcpy(blob.at(root), &data, sizeof data);
    ok = ok && blob.finish(core::kBlobHeightField, core::kHeightFieldCookVersion);
    return ok ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

}  // namespace phys
}  // namespace ages
