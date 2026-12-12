// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Landscape/Private/Materials/MaterialExpressionLandscapeLayerBlend.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Layer blend arithmetic: weight and height layers share one normalised sum,
// then alpha layers are laid over the result in order.
#ifndef AGES_TERRAIN_LAYER_BLEND_HLSL
#define AGES_TERRAIN_LAYER_BLEND_HLSL

#define AGES_TERRAIN_BLEND_WEIGHT 0
#define AGES_TERRAIN_BLEND_ALPHA 1
#define AGES_TERRAIN_BLEND_HEIGHT 2

float AgesTerrainHeightWeight(float weight, float height)
{
    return clamp(lerp(-1.0, 1.0, weight) + height, 0.0001, 1.0);
}

// Divides by the sum only when it is above 1.
float AgesTerrainInverseWeightSum(float sum)
{
    return 1.0 / max(sum, 1.0);
}

#endif
