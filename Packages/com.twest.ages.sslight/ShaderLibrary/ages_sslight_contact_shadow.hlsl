// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// For material shaders: the screen-space shadow of the current pixel, 1 = lit.
#ifndef AGES_SSLIGHT_CONTACT_SHADOW_HLSL
#define AGES_SSLIGHT_CONTACT_SHADOW_HLSL

Texture2D<float> AgesSS_ContactShadowTexture;
uint AgesSS_ContactShadowValid; // 0 (also when unset): everything is lit

float AgesContactShadow(float2 pixel_position)
{
    return AgesSS_ContactShadowValid != 0u ? AgesSS_ContactShadowTexture.Load(int3(pixel_position, 0)) : 1.0;
}

#endif
