// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/TextureGraph/Shaders/Expressions/Expression_Blend.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_TG_UE_BLENDMODES_HLSL
#define AGES_TG_UE_BLENDMODES_HLSL

// AGES: one function per mode value of the catalogue instead of one entry point per mode;
// ignore-alpha and clamp are arguments instead of permutations.
float4 AgesTgOverlay(float4 base, float4 overlay)
{
	return lerp(2 * base * overlay, 1 - 2 * (1 - base) * (1 - overlay), 1 - step(base, 0.5));
}

// Modes: 0 normal, 1 add, 2 subtract, 3 multiply, 4 divide, 6 overlay, 11 min, 12 max, 13 difference, 14 step.
float4 AgesTgBlendValue(uint Mode, float4 Background, float4 Foreground)
{
	switch (Mode)
	{
		case 1:  return Background + Foreground;
		case 2:  return Background - Foreground;
		case 3:  return Foreground * Background;
		case 4:  return saturate(Background / Foreground);
		case 6:  return AgesTgOverlay(Background, Foreground);
		case 11: return min(Background, Foreground);
		case 12: return max(Background, Foreground);
		case 13: return abs(Background - Foreground);
		case 14: return 1 - step(Foreground, Background);
		default: return Foreground;
	}
}

float4 AgesTgBlendApply(float4 Background, float4 Value, float Mask, float Opacity, bool IgnoreAlpha, bool Clamp)
{
	float MaskingValue = saturate(Mask) * Opacity;
	float4 FinalColor = IgnoreAlpha
		? float4(lerp(Background.rgb, Value.rgb, MaskingValue), Background.a)
		: lerp(Background, Value, MaskingValue);
	return Clamp ? saturate(FinalColor) : FinalColor;
}
#endif
