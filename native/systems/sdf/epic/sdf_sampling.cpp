// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Developer/MeshUtilities/Private/MeshRepresentationCommon.cpp
//             (UniformSampleHemisphere, GenerateStratifiedUniformHemisphereSamples);
//           Engine/Source/Runtime/Core/Public/Math/RandomStream.h (FRandomStream::MutateSeed, GetFraction);
//           Engine/Shaders/Private/DistanceFieldLightingShared.ush (SampleSparseMeshSignedDistanceField);
//           Engine/Shaders/Private/MeshDistanceFieldCommon.ush (DistanceToNearestSurfaceForObject)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <string.h>

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_sdf_epic.h"

namespace {

float next_fraction(uint32_t* seed)
{
    *seed = *seed * 196314165u + 907633515u;
    const uint32_t bits = 0x3F800000u | (*seed >> 9);
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f - 1.0f;
}

// Concentric disk sample mapped to the +z hemisphere (Shirley and Chiu).
void hemisphere(float u1, float u2, float out[3])
{
    const float x = u1 * 2.0f - 1.0f;
    const float y = u2 * 2.0f - 1.0f;
    if (x == 0.0f && y == 0.0f) {
        out[0] = out[1] = out[2] = 0.0f;
        return;
    }
    float r, theta;
    if (__builtin_fabsf(x) > __builtin_fabsf(y)) {
        r = x;
        theta = ages::dmath::kPi / 4.0f * (y / x);
    } else {
        r = y;
        theta = ages::dmath::kPi / 2.0f - ages::dmath::kPi / 4.0f * (x / y);
    }
    float s, c;
    ages::dmath::sincos(theta, &s, &c);
    const float r2 = r * r;
    const float k = ages::dmath::sqrt(2.0f - r2);
    out[0] = r * c * k;
    out[1] = r * s * k;
    out[2] = 1.0f - r2;  // AGES-AXIS-OK: sample space, not a world axis
}

float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
float maxf(float a, float b) { return a > b ? a : b; }
float minf(float a, float b) { return a < b ? a : b; }

}  // namespace

extern "C" void ages_sdf_epic_sample_directions(float out_directions[AGES_SDF_EPIC_DIRECTION_COUNT][3])
{
    uint32_t seed = 0;
    uint32_t n = 0;
    for (int set = 0; set < 2; ++set) {
        for (int ix = 0; ix < 7; ++ix) {
            for (int iy = 0; iy < 7; ++iy) {
                const float u1 = next_fraction(&seed);
                const float u2 = next_fraction(&seed);
                float* d = out_directions[n++];
                hemisphere((float(ix) + u1) / 7.0f, (float(iy) + u2) / 7.0f, d);
                if (set == 1) d[2] = -d[2];  // AGES-AXIS-OK: sample space
            }
        }
    }
}

extern "C" float ages_sdf_epic_sample(const ages_sdf_epic_field* field, const float volume_position[3])
{
    const ages_sdf_asset_mip& mip = *field->mip;
    int32_t cell[3];
    float local[3];
    for (int a = 0; a < 3; ++a) {
        float p = volume_position[a] * mip.volume_to_indirection_scale[a] + mip.volume_to_indirection_add[a];
        const float last = float(mip.dims[a]) - 1e-4f;
        p = p > 0.0f ? (p < last ? p : last) : 0.0f;  // a NaN from a hostile blob becomes 0
        cell[a] = int32_t(p);
        if (cell[a] >= mip.dims[a]) cell[a] = mip.dims[a] - 1;
        local[a] = (p - float(cell[a])) * float(AGES_SDF_UNIQUE_BRICK_SIZE);
    }
    const uint32_t index = uint32_t((cell[2] * mip.dims[1] + cell[1]) * mip.dims[0] + cell[0]);  // AGES-AXIS-OK: volume space
    const uint32_t brick = field->indirection[index];
    if (brick == AGES_SDF_INVALID_BRICK) return mip.encode_scale + mip.encode_bias;

    // The GPU's trilinear filter over the 8^3 brick.
    const uint8_t* voxels = field->bricks + uint64_t(brick) * AGES_SDF_BRICK_BYTES;
    int32_t i[3];
    float f[3];
    for (int a = 0; a < 3; ++a) {
        i[a] = int32_t(local[a]);
        if (i[a] > 6) i[a] = 6;
        f[a] = clampf(local[a] - float(i[a]), 0.0f, 1.0f);
    }
    float corner[8];
    for (int c = 0; c < 8; ++c) {
        const int x = i[0] + (c & 1), y = i[1] + ((c >> 1) & 1), z = i[2] + ((c >> 2) & 1);
        corner[c] = float(voxels[(z * 8 + y) * 8 + x]);
    }
    const float x0 = corner[0] + (corner[1] - corner[0]) * f[0];
    const float x1 = corner[2] + (corner[3] - corner[2]) * f[0];
    const float x2 = corner[4] + (corner[5] - corner[4]) * f[0];
    const float x3 = corner[6] + (corner[7] - corner[6]) * f[0];
    const float y0 = x0 + (x1 - x0) * f[1];
    const float y1 = x2 + (x3 - x2) * f[1];
    const float v = y0 + (y1 - y0) * f[2];
    return v / 255.0f * mip.encode_scale + mip.encode_bias;
}

extern "C" float ages_sdf_epic_object_distance(const ages_sdf_epic_field* field, const float volume_position[3],
                                               const float volume_extent[3], const float volume_to_world_scale[3],
                                               float max_distance)
{
    float clamped[3], to_box[3];
    float outside_sq = 0.0f, scale_min = volume_to_world_scale[0];
    for (int a = 0; a < 3; ++a) {
        clamped[a] = clampf(volume_position[a], -volume_extent[a], volume_extent[a]);
        to_box[a] = (__builtin_fabsf(volume_position[a]) - volume_extent[a]) * volume_to_world_scale[a];
        const float o = maxf(to_box[a], 0.0f);
        outside_sq += o * o;
        scale_min = minf(scale_min, volume_to_world_scale[a]);
    }
    const float inside = minf(0.0f, maxf(to_box[0], maxf(to_box[1], to_box[2])));
    const float to_surface_box = ages::dmath::sqrt(outside_sq) + inside;
    if (!(to_surface_box < max_distance)) return max_distance;
    float d = ages_sdf_epic_sample(field, clamped) * scale_min + maxf(0.0f, to_surface_box);
    d = maxf(d, to_surface_box);  // no negative distance outside the box
    return minf(d, max_distance);
}
