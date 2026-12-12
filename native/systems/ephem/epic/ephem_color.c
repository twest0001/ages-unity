// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/CelestialVault/Source/CelestialVault/Private/CelestialMaths.cpp (BVtoLinearColor),
//           Engine/Source/Runtime/Core/Private/Math/Color.cpp (FLinearColor::MakeFromColorTemperature)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Star colour from the B-V colour index.

#include "ages/epic/ages_ephem_epic.h"

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

void ages_ephem_epic_bv_color(float bv, float out_rgb[3])
{
    // https://en.wikipedia.org/wiki/Color_index; the model holds for [-0.4, 2.0].
    bv = clampf(bv, -0.4f, 2.0f);
    const float k1 = 0.92f * bv + 1.7f;
    const float k2 = 0.92f * bv + 0.62f;
    const float temp = clampf(4600.0f * (1.0f / k1 + 1.0f / k2), 1000.0f, 15000.0f);

    // Approximate Planckian locus in CIE 1960 UCS.
    const float u = (0.860117757f + 1.54118254e-4f * temp + 1.28641212e-7f * temp * temp)
                    / (1.0f + 8.42420235e-4f * temp + 7.08145163e-7f * temp * temp);
    const float v = (0.317398726f + 4.22806245e-5f * temp + 4.20481691e-8f * temp * temp)
                    / (1.0f - 2.89741816e-5f * temp + 1.61456053e-7f * temp * temp);

    const float x = 3.0f * u / (2.0f * u - 8.0f * v + 4.0f);
    const float y = 2.0f * v / (2.0f * u - 8.0f * v + 4.0f);
    const float z = 1.0f - x - y;

    // Luminance 1, then XYZ to RGB with BT.709 primaries.
    const float cie_x = 1.0f / y * x;
    const float cie_z = 1.0f / y * z;
    const float r = 3.2404542f * cie_x + -1.5371385f + -0.4985314f * cie_z;
    const float g = -0.9692660f * cie_x + 1.8760108f + 0.0415560f * cie_z;
    const float b = 0.0556434f * cie_x + -0.2040259f + 1.0572252f * cie_z;
    out_rgb[0] = r > 0.0f ? r : 0.0f;
    out_rgb[1] = g > 0.0f ? g : 0.0f;
    out_rgb[2] = b > 0.0f ? b : 0.0f;
}
