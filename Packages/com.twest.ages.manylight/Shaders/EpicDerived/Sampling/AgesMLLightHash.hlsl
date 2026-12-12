// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/MegaLights/MegaLightsVisibility.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Per-tile two-bit Bloom filters of the lights that were visible (4 words) and
// hidden (2 words) last frame.
#ifndef AGES_ML_LIGHT_HASH_HLSL
#define AGES_ML_LIGHT_HASH_HLSL

#include "../../../ShaderLibrary/ages_manylight_random.hlsl"

#define AGES_ML_VISIBLE_WORDS 4
#define AGES_ML_HIDDEN_WORDS 2

uint AgesMLBits(uint value, uint count, uint offset) { return (value >> offset) & ((1u << count) - 1u); }

bool AgesMLIsLightVisible(uint hash_[AGES_ML_VISIBLE_WORDS], uint lightIndex)
{
    uint h = AgesMLXxHash32(lightIndex);
    uint word0 = AgesMLBits(h, 2, 0);
    uint word1 = AgesMLBits(h, 2, 2);
    bool test0 = (hash_[word0] & (1u << AgesMLBits(h, 5, 4))) != 0;
    bool test1 = (hash_[word1] & (1u << AgesMLBits(h, 5, 9))) != 0;
    return test0 && test1;
}

void AgesMLMarkVisibleLight(inout uint hash_[AGES_ML_VISIBLE_WORDS], uint lightIndex)
{
    uint h = AgesMLXxHash32(lightIndex);
    hash_[AgesMLBits(h, 2, 0)] |= 1u << AgesMLBits(h, 5, 4);
    hash_[AgesMLBits(h, 2, 2)] |= 1u << AgesMLBits(h, 5, 9);
}

bool AgesMLIsLightHidden(StructuredBuffer<uint> buffer_, uint tileIndex, uint lightIndex)
{
    uint h = AgesMLXxHash32(lightIndex);
    uint word0 = AgesMLBits(h, 1, 0);
    uint word1 = AgesMLBits(h, 1, 1);
    uint base = tileIndex * AGES_ML_HIDDEN_WORDS;
    bool test0 = (buffer_[base + word0] & (1u << AgesMLBits(h, 5, 2))) != 0;
    bool test1 = (buffer_[base + word1] & (1u << AgesMLBits(h, 5, 7))) != 0;
    return test0 && test1;
}

void AgesMLMarkHiddenLight(inout uint hash_[AGES_ML_HIDDEN_WORDS], uint lightIndex)
{
    uint h = AgesMLXxHash32(lightIndex);
    hash_[AgesMLBits(h, 1, 0)] |= 1u << AgesMLBits(h, 5, 2);
    hash_[AgesMLBits(h, 1, 1)] |= 1u << AgesMLBits(h, 5, 7);
}

#endif
