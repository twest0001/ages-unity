// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualTextureCommon.ush (TextureLoadVirtualPageTableInternal, the packed request)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changed: the word is returned (the engine stores it) instead of being appended to a
// buffer. With several textures in one pixel the caller picks one per frame.
#ifndef AGES_VT_FEEDBACK_HLSL
#define AGES_VT_FEEDBACK_HLSL

#include "AgesVtCommon.hlsl"

// x | y << 12 | (level + 3) << 24 | tableID << 28, as ages_vt.h. mipBias is
// negative for a target smaller than the screen. AGES_VT_FEEDBACK_EMPTY outside.
uint AgesVtFeedbackWord(AgesVtGpuTexture t, float3 positionCR, float3 ddxP, float3 ddyP, float mipBias, float noise)
{
    const AgesVtLookup l = AgesVtComputeLookup(t, positionCR, ddxP, ddyP, mipBias, noise);
    if (!l.inside)
        return AGES_VT_FEEDBACK_EMPTY;
    const int maxLevel = (int)t.table.z;
    const uint level = (uint)clamp(l.level, 0, maxLevel);
    const uint2 page = (uint2)l.pages >> level;
    // Biased by 3, so that the CPU can see requests for more detail than exists.
    const uint feedbackLevel = (uint)clamp(l.level + (int)AGES_VT_FEEDBACK_LEVEL_BIAS, 0,
                                           maxLevel + (int)AGES_VT_FEEDBACK_LEVEL_BIAS);
    return t.table.w | page.x | (page.y << 12) | (feedbackLevel << 24);
}

#endif
