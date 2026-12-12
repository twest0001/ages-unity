// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/TextureGraph/Shaders/Expressions/Expression_Levels.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_TG_UE_LEVELS_HLSL
#define AGES_TG_UE_LEVELS_HLSL

// AGES: auto levels (histogram) removed; the grayscale branch is chosen by an argument and
// takes luma from the caller; High is kept at least 1e-6 above Low to avoid a division by zero.
float AgesTgLevelsCurve(float Value, float LowInput, float HighInput, float MidInput)
{
	float Range = max(HighInput - LowInput, 1e-6);
	// Map incoming value to input range
	float ValueRanged = saturate((Value - LowInput) / Range);
	// Map mid to iput range within an epsilon
	float MidRanged = clamp((MidInput - LowInput) / Range, 0.001, 0.9999);
	// 0.5 = EvalRange(Mid) ^ MidExponent
	float MidExponent = log(0.5) / log(MidRanged);
	return pow(ValueRanged, MidExponent);
}

float4 AgesTgLevels(float4 Color, float SourceValue, bool Gray, float Low, float Mid, float High, float OutLow, float OutHigh)
{
	float LeveledValue = AgesTgLevelsCurve(SourceValue, Low, High, Mid);
	LeveledValue = OutLow + LeveledValue * (OutHigh - OutLow);
	if (Gray)
		return float4(LeveledValue.xxx, 1.0);
	// The new grayscale level is used to scale the color darker or brighter
	float Ratio = (SourceValue == 0 ? 0.0 : LeveledValue / SourceValue);
	return float4(Color.rgb * Ratio, 1.0);
}
#endif
