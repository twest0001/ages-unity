// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/TextureGraph/Shaders/Expressions/Expression_NormalFromHeightMap.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_TG_UE_NORMALFROMHEIGHT_HLSL
#define AGES_TG_UE_NORMALFROMHEIGHT_HLSL

// AGES: takes the four height samples as arguments. "Up" is the neighbour above in the
// image, so the result keeps UE's green-down convention.
float3 AgesTgNormalFromHeight(float SampleLeft, float SampleRight, float SampleUp, float SampleDown, float Strength)
{
	float3 Horizontal = float3(float2(2, 0), ((SampleRight - SampleLeft) * Strength));
	float3 Vertical = float3(float2(0, 2), ((SampleUp - SampleDown) * Strength));
	return normalize(cross(Horizontal, Vertical)) * 0.5 + 0.5;
}
#endif
