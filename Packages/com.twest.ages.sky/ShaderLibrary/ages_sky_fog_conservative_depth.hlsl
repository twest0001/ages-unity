// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Per froxel column, the furthest scene depth among the pixels it covers (raw
// device depth). Volumetric fog skips lighting froxels that lie entirely behind
// it. Dispatch over view_grid.xy before the light scattering kernel, and keep
// the result for the next frame. A 32-bit float target is recommended: far
// reversed depths are close to zero.
#ifndef AGES_SKY_FOG_CONSERVATIVE_DEPTH_HLSL
#define AGES_SKY_FOG_CONSERVATIVE_DEPTH_HLSL

#include "ages_sky_common.hlsl"

[numthreads(8, 8, 1)]
void AgesSkyFogConservativeDepthCS(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= AgesSky.volumetric_fog.view_grid.xy))
    {
        return;
    }

    uint pixelSize = AgesSky.volumetric_fog.view_grid.w;
    uint2 viewSize = uint2(AgesSky.view.viewport.xy);
    uint2 first = min(id.xy * pixelSize, viewSize - 1);
    uint2 end = min(first + pixelSize, viewSize);

    float furthest = AgesSkyNearRawDepth();
    [loop] for (uint y = first.y; y < end.y; ++y)
    {
        [loop] for (uint x = first.x; x < end.x; ++x)
        {
            furthest = AgesSkyFurtherDepth(furthest, AGES_SKY_LOAD_SCENE_DEPTH(int2(x, y)));
        }
    }
    AgesSkyFogConservativeDepthUav[id.xy] = furthest;
}

#endif
