// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Core/Public/Math/RandomStream.h,
//   Engine/Plugins/PCG/Source/PCG/Public/Helpers/PCGHelpers.h, Private/Helpers/PCGHelpers.cpp,
//   Private/PCGSettings.cpp, Public/PCGCommon.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The random stream and seed combination, bit for bit (DESIGN section 6).
#ifndef AGES_PCG_EPIC_RANDOM_HPP
#define AGES_PCG_EPIC_RANDOM_HPP

#include <stdint.h>
#include <string.h>

#include "epic/data/math.hpp"

namespace ages {
namespace pcg {

constexpr int32_t kDefaultSeed = 42;  // nodes that don't use a seed
constexpr double kSeedQuantumMeters = 0.01;

constexpr int32_t compute_seed(int32_t a)
{
    return static_cast<int32_t>(static_cast<uint32_t>(a) * 196314165u + 907633515u);
}
constexpr int32_t compute_seed(int32_t a, int32_t b)
{
    return static_cast<int32_t>((static_cast<uint32_t>(a) * 196314165u + 907633515u) ^
                                (static_cast<uint32_t>(b) * 73148459u + 453816763u));
}
constexpr int32_t compute_seed(int32_t a, int32_t b, int32_t c)
{
    return static_cast<int32_t>(static_cast<uint32_t>(compute_seed(a, b)) ^
                                (static_cast<uint32_t>(c) * 34731343u + 453816743u));
}

// The node seed a task runs with.
constexpr int32_t effective_node_seed(bool uses_seed, int32_t node_seed, int32_t generator_seed)
{
    return uses_seed ? compute_seed(node_seed, generator_seed) : kDefaultSeed;
}

// Seed from a position in canonical axes; `quantum` is host units per step.
inline int32_t seed_from_position(Vec3 canonical, double quantum)
{
    const double inv = quantum > 0.0 ? 1.0 / quantum : 1.0;
    return compute_seed(to_i32(canonical.x * inv), to_i32(canonical.y * inv), to_i32(canonical.z * inv));
}

struct RandomStream {
    uint32_t state;

    explicit RandomStream(int32_t seed = 0) : state(static_cast<uint32_t>(seed)) {}

    void mutate() { state = state * 196314165u + 907633515u; }
    // [0, 1)
    float frand()
    {
        mutate();
        const uint32_t bits = 0x3F800000u | (state >> 9);
        float out;
        memcpy(&out, &bits, sizeof out);
        return out - 1.0f;
    }
    uint32_t unsigned_int()
    {
        mutate();
        return state;
    }
    // [0, n)
    int32_t rand_helper(int32_t n)
    {
        if (n <= 0) return 0;
        const int64_t v = static_cast<int64_t>(frand() * static_cast<float>(n));
        return static_cast<int32_t>(v < n - 1 ? v : n - 1);
    }
    // [lo, hi]
    int32_t rand_range(int32_t lo, int32_t hi)
    {
        return static_cast<int32_t>(static_cast<uint32_t>(lo) +
                                    static_cast<uint32_t>(rand_helper(static_cast<int32_t>(
                                        static_cast<uint32_t>(hi) - static_cast<uint32_t>(lo) + 1u))));
    }
    double frand_range(double lo, double hi) { return lo + (hi - lo) * static_cast<double>(frand()); }
    // Uniform in the unit sphere's directions.
    Vec3 unit_vector()
    {
        Vec3 r;
        double l;
        do {
            r.x = frand() * 2.f - 1.f;
            r.y = frand() * 2.f - 1.f;
            r.z = frand() * 2.f - 1.f;
            l = length_sq(r);
        } while (l > 1.0 || l < kKindaSmall);
        return r / dsqrt(l);
    }
};

}  // namespace pcg
}  // namespace ages

#endif
