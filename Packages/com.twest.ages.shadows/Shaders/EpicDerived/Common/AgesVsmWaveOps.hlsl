// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/WaveOpUtil.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Aggregated atomics. With AGES_VSM_WAVE_OPS the increment is merged per wave,
// otherwise these are plain InterlockedAdd. Every active lane must target the
// same destination. Scalar value only.
#ifndef AGES_VSM_WAVE_OPS_HLSL
#define AGES_VSM_WAVE_OPS_HLSL

#if AGES_VSM_WAVE_OPS

#define AGES_VSM_WAVE_ADD(dest, value)                                          \
    {                                                                           \
        const uint agesNumToAdd = WaveActiveCountBits(true) * (value);          \
        if (WaveIsFirstLane())                                                  \
            InterlockedAdd(dest, agesNumToAdd);                                 \
    }

#define AGES_VSM_WAVE_ADD_ORIGINAL(dest, value, original)                       \
    {                                                                           \
        const uint agesNumToAdd = WaveActiveCountBits(true) * (value);          \
        uint agesBase = 0u;                                                     \
        if (WaveIsFirstLane())                                                  \
            InterlockedAdd(dest, agesNumToAdd, agesBase);                       \
        original = WaveReadLaneFirst(agesBase) + WavePrefixCountBits(true) * (value); \
    }

#define AGES_VSM_WAVE_ADD_SIGNED_ORIGINAL(dest, value, original)                \
    {                                                                           \
        const int agesNumToAdd = int(WaveActiveCountBits(true)) * (value);      \
        int agesBase = 0;                                                       \
        if (WaveIsFirstLane())                                                  \
            InterlockedAdd(dest, agesNumToAdd, agesBase);                       \
        original = WaveReadLaneFirst(agesBase) + int(WavePrefixCountBits(true)) * (value); \
    }

#define AGES_VSM_WAVE_OR(dest, value)                                           \
    {                                                                           \
        const uint agesOr = WaveActiveBitOr(value);                             \
        if (WaveIsFirstLane())                                                  \
            InterlockedOr(dest, agesOr);                                        \
    }

#else // AGES_VSM_WAVE_OPS

#define AGES_VSM_WAVE_ADD(dest, value)                             InterlockedAdd(dest, value)
#define AGES_VSM_WAVE_ADD_ORIGINAL(dest, value, original)          InterlockedAdd(dest, value, original)
#define AGES_VSM_WAVE_ADD_SIGNED_ORIGINAL(dest, value, original)   InterlockedAdd(dest, value, original)
#define AGES_VSM_WAVE_OR(dest, value)                              InterlockedOr(dest, value)

#endif // AGES_VSM_WAVE_OPS

#endif // AGES_VSM_WAVE_OPS_HLSL
