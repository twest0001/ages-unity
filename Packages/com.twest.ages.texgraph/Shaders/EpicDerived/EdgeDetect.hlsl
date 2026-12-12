// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/TextureGraph/Shaders/Expressions/Expression_EdgeDetect.usf
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_TG_UE_EDGEDETECT_HLSL
#define AGES_TG_UE_EDGEDETECT_HLSL

// AGES: sampling goes through AGES_TG_EDGE_SAMPLE(uv), defined by the including kernel.
float AgesTgEdgeIntensity(float4 Color)
{
	return sqrt((Color.x * Color.x) + (Color.y * Color.y) + (Color.z * Color.z));
}

float3 AgesTgSobel(float StepX, float StepY, float2 Center)
{
	float TopLeft = AgesTgEdgeIntensity(AGES_TG_EDGE_SAMPLE(Center + float2(-StepX, StepY)));
	float Left = AgesTgEdgeIntensity(AGES_TG_EDGE_SAMPLE(Center + float2(-StepX, 0)));
	float BottomLeft = AgesTgEdgeIntensity(AGES_TG_EDGE_SAMPLE(Center + float2(-StepX, -StepY)));
	float Top = AgesTgEdgeIntensity(AGES_TG_EDGE_SAMPLE(Center + float2(0, StepY)));
	float Bottom = AgesTgEdgeIntensity(AGES_TG_EDGE_SAMPLE(Center + float2(0, -StepY)));
	float TopRight = AgesTgEdgeIntensity(AGES_TG_EDGE_SAMPLE(Center + float2(StepX, StepY)));
	float Right = AgesTgEdgeIntensity(AGES_TG_EDGE_SAMPLE(Center + float2(StepX, 0)));
	float BottomRight = AgesTgEdgeIntensity(AGES_TG_EDGE_SAMPLE(Center + float2(StepX, -StepY)));

	float X = TopLeft + 2.0 * Left + BottomLeft - TopRight - 2.0 * Right - BottomRight;
	float Y = -TopLeft - 2.0 * Top - TopRight + BottomLeft + 2.0 * Bottom + BottomRight;
	float Color = sqrt((X * X) + (Y * Y));
	return float3(Color, Color, Color);
}
#endif
