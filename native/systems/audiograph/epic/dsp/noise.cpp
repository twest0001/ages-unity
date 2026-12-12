// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Private/Noise.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0: see noise.hpp. The unused A0 filter gain is dropped.
#include "epic/dsp/noise.hpp"

namespace ages {
namespace ag {
namespace dsp {

void PinkNoise::init(uint64_t seed)
{
    noise.init(seed);
    for (int i = 0; i < 4; ++i) {
        x_z[i] = 0.f;
        y_z[i] = 0.f;
    }
}

float PinkNoise::generate()
{
    constexpr float kA[3] = {-2.494956002f, 2.017265875f, -0.522189400f};
    constexpr float kB[4] = {0.049922035f, -0.095993537f, 0.050612699f, -0.004408786f};

    x_z[0] = noise.generate(); // Xn
    const float yn = x_z[0] * kB[0] + x_z[1] * kB[1] + x_z[2] * kB[2] + x_z[3] * kB[3]
                   - y_z[0] * kA[0] - y_z[1] * kA[1] - y_z[2] * kA[2];

    x_z[3] = x_z[2];
    x_z[2] = x_z[1];
    x_z[1] = x_z[0];
    y_z[3] = y_z[2];
    y_z[2] = y_z[1];
    y_z[1] = y_z[0];
    y_z[0] = yn;
    return yn;
}

} // namespace dsp
} // namespace ag
} // namespace ages
