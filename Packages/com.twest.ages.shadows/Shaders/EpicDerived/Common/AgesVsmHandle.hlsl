// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapHandle.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_VSM_HANDLE_HLSL
#define AGES_VSM_HANDLE_HLSL

#include "AgesVsmDefinitions.hlsl"

// A shadow map id plus the (often compile-time known) single-page property.
struct AgesVsmHandle
{
    uint id;
    bool isSinglePageSm;

    // Note: signed offset, can go both ways.
    AgesVsmHandle MakeOffset(int offset)
    {
        AgesVsmHandle result;
        result.id = uint(int(id) + offset);
        result.isSinglePageSm = isSinglePageSm;
        return result;
    }

    bool IsValid()      { return id != 0xFFFFFFFFu; }
    bool IsSinglePage() { return isSinglePageSm; }
    uint GetDataIndex() { return id; }
};

AgesVsmHandle AgesVsmMakeHandle(uint vsmId)
{
    AgesVsmHandle result;
    result.id = vsmId;
    result.isSinglePageSm = vsmId < uint(AGES_VSM_MAX_SINGLE_PAGE_MAPS);
    return result;
}

AgesVsmHandle AgesVsmMakeHandleDirectional(uint vsmId)
{
    AgesVsmHandle result;
    result.id = vsmId;
    result.isSinglePageSm = false;
    return result;
}

AgesVsmHandle AgesVsmMakeHandleFromFullIndex(uint fullIndex)
{
    AgesVsmHandle result;
    result.id = fullIndex + uint(AGES_VSM_MAX_SINGLE_PAGE_MAPS);
    result.isSinglePageSm = false;
    return result;
}

AgesVsmHandle AgesVsmMakeInvalidHandle()
{
    AgesVsmHandle result;
    result.id = 0xFFFFFFFFu;
    result.isSinglePageSm = false;
    return result;
}

#endif // AGES_VSM_HANDLE_HLSL
