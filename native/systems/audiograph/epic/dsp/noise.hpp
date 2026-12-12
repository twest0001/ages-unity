// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/SignalProcessing/Public/DSP/Noise.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - FRandomStream -> ages::ag::Rng (xoshiro128**), so random sequences differ
//    from UE's (DESIGN section 15, decision 5).
//  - No default seed from the cycle counter: the caller passes the node seed.
//  - Plain structs set up by init(), so they live in op state.
#ifndef AGES_AG_EPIC_DSP_NOISE_HPP
#define AGES_AG_EPIC_DSP_NOISE_HPP

#include "src/ag_op.hpp"

namespace ages {
namespace ag {
namespace dsp {

// FWhiteNoise: uniform in [-1, 1).
struct WhiteNoise {
    Rng rng;

    void init(uint64_t seed) { rng_seed(&rng, seed); }
    float generate() { return (rng_unit(&rng) * 2.f) - 1.0f; }
    float generate(float scale, float add) { return generate() * scale + add; }
};

// FPinkNoise.
struct PinkNoise {
    WhiteNoise noise;
    float x_z[4];
    float y_z[4];

    void init(uint64_t seed);
    float generate();
};

} // namespace dsp
} // namespace ag
} // namespace ages

#endif
