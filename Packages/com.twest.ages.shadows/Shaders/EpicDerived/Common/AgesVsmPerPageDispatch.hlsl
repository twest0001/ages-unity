// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapPerPageDispatch.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Per-thread indexing over every page of a binned list of shadow maps. The
// template work type of the original became a setup struct that the kernel loops
// over itself. Needs AGES_VSM_BIND_PROJECTION.
#ifndef AGES_VSM_PER_PAGE_DISPATCH_HLSL
#define AGES_VSM_PER_PAGE_DISPATCH_HLSL

#include "AgesVsmProjectionStructs.hlsl"

#define AGES_VSM_PER_PAGE_THREAD_GROUP_SIZE_XY 8

AGES_VSM_BUFFER(uint, _AgesVsmShadowMapIds);
uint _AgesVsmNumShadowMapIds;
uint _AgesVsmShadowMapIdsOffset;
uint _AgesVsmPerPageDispatchDimXY;
uint _AgesVsmUseThreadPerId;

struct AgesVsmPerPageSetup
{
    bool valid;
    AgesVsmHandle handle;
    uint2 loopStart;
    uint  loopStride;
    uint  mipLevelStart;
    uint  mipLevelEnd;

    uint GetLoopEnd(uint mipLevel)
    {
        return uint(AGES_VSM_LEVEL0_DIM_PAGES) >> mipLevel;
    }
};

AgesVsmPerPageSetup AgesVsmSetupPerPage(uint3 dispatchThreadId)
{
    AgesVsmPerPageSetup s;
    s.valid = false;
    s.handle = AgesVsmMakeInvalidHandle();
    s.loopStart = uint2(0u, 0u);
    s.loopStride = 1u;
    s.mipLevelStart = 0u;
    s.mipLevelEnd = 0u;

    if (_AgesVsmUseThreadPerId != 0u)
    {
        // One thread does all the work of one map.
        const uint linearThreadId = dispatchThreadId.y * _AgesVsmPerPageDispatchDimXY + dispatchThreadId.x;
        if (linearThreadId < _AgesVsmNumShadowMapIds)
        {
            s.valid = true;
            s.handle = AgesVsmMakeHandle(_AgesVsmShadowMapIds[_AgesVsmShadowMapIdsOffset + linearThreadId]);
        }
    }
    else
    {
        s.valid = true;
        s.handle = AgesVsmMakeHandle(_AgesVsmShadowMapIds[_AgesVsmShadowMapIdsOffset + dispatchThreadId.z]);
        s.loopStart = dispatchThreadId.xy;
        s.loopStride = _AgesVsmPerPageDispatchDimXY;
    }

    if (!s.valid)
        return s;

    if (s.handle.IsSinglePage())
    {
        s.mipLevelStart = uint(AGES_VSM_MAX_MIP_LEVELS - 1);
        s.mipLevelEnd = uint(AGES_VSM_MAX_MIP_LEVELS);
    }
    else
    {
        const AgesVsmProjection projection = AgesVsmGetProjection(s.handle);
        s.mipLevelStart = projection.minMipLevel;
        s.mipLevelEnd = uint(AGES_VSM_MAX_MIP_LEVELS);
        if (projection.lightType == AGES_VSM_LIGHT_TYPE_DIRECTIONAL)
            s.mipLevelEnd = 1u;
    }
    return s;
}

#endif // AGES_VSM_PER_PAGE_DISPATCH_HLSL
