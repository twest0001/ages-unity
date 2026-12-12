// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/TextureGraph/Shaders/Expressions/Expression_Warp.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_TG_UE_DIRECTIONALWARP_HLSL
#define AGES_TG_UE_DIRECTIONALWARP_HLSL

// AGES: the directional variant only, as a function from uv to the source uv.
float2 AgesTgDirectionalWarpUV(float2 InUV, float MaskValue, float Intensity, float AngleRad)
{
	// We premultiply the intensity with mask. Whites get maximum intensity and blacks none.
	float IntensityValue = Intensity * MaskValue * 0.1;
	float2 Dir = float2(cos(AngleRad), sin(AngleRad));
	return Dir * IntensityValue + InUV;
}
#endif
