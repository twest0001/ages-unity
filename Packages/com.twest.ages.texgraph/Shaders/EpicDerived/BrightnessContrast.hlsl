// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/TextureGraph/Shaders/ShaderUtil.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_TG_UE_BRIGHTNESSCONTRAST_HLSL
#define AGES_TG_UE_BRIGHTNESSCONTRAST_HLSL

// AGES: only AdjustBrightnessAndContrast.
float4 AgesTgBrightnessContrast(float4 Color, float Brightness, float Contrast)
{
	float MidPoint = 0.5 + Brightness;
	return saturate(lerp(MidPoint, Color + Brightness, Contrast));
}
#endif
