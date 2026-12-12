// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/Substrate/Substrate.ush (vertical layering parameter blending)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: works on the library's AgesMatLayer; the top slab's diffuse albedo
// stands for its scattering albedo; no F90 baking, specular profiles, glints or
// haziness. Include after AgesMatLayer is declared.
#ifndef AGES_MAT_COAT_BLEND_HLSL
#define AGES_MAT_COAT_BLEND_HLSL

#include "ages_mat_layering_terms.hlsl"

// Folds `top`, lying on `base`, into `base`. Returns the new coverage weight.
float AgesMatCoatBlend(inout AgesMatLayer base, AgesMatLayer top, float baseWeight, float topWeight,
                       AgesMatInputs input)
{
    const AgesMatLayeringInfo info = AgesMatVerticalLayeringInfo(saturate(topWeight), saturate(baseWeight));
    const float NoV = saturate(abs(dot(input.normalWS, input.viewDirWS)) + 0.00001f);
    const float3 slabT =
        AgesMatSlabTransmittance(top.meanFreePath, top.thickness, AgesMatRefractedNoV(top.f0.g, NoV))
        * AgesMatSlabTransmittance(top.meanFreePath, top.thickness, 1.0f);

    const float inverse = 1.0f / max(0.00001f, info.coverage);
    const float topToBottom = saturate((info.topAndBottom * dot(slabT, 0.33f.xxx) + info.onlyBottom) * inverse);
    const float3 bottomColor = (info.topAndBottom * slabT + info.onlyBottom) * inverse;
    const float topFactor = info.surfaceTop * inverse;

    base.thickness += saturate(topWeight) * top.thickness;
    base.emissive = bottomColor * base.emissive + topFactor * top.emissive;
    base.diffuseAlbedo = saturate(bottomColor * base.diffuseAlbedo + topFactor * top.diffuseAlbedo);
    base.f0 = saturate(bottomColor * base.f0 + topFactor * top.f0);
    base.f90 = saturate(bottomColor * base.f90 + topFactor * top.f90);
    base.fuzzColor = saturate(bottomColor * base.fuzzColor + topFactor * top.fuzzColor);

    base.roughness = lerp(top.roughness, base.roughness, topToBottom);
    base.roughness2 = lerp(top.roughness2, base.roughness2, topToBottom);
    base.roughness2Weight = lerp(top.roughness2Weight, base.roughness2Weight, topToBottom);
    base.fuzzAmount = lerp(top.fuzzAmount, base.fuzzAmount, topToBottom);
    base.fuzzRoughness = lerp(top.fuzzRoughness, base.fuzzRoughness, topToBottom);
    base.occlusion = lerp(top.occlusion, base.occlusion, topToBottom);
    base.normalTS = lerp(top.normalTS, base.normalTS, topToBottom);
    base.normalStrength = lerp(top.normalStrength, base.normalStrength, topToBottom);

    base.anisotropy = 0.0f;
    base.meanFreePath *= topToBottom;
    return info.coverage;
}

#endif
