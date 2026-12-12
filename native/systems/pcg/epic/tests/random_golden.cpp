// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Core/Public/Math/RandomStream.h, Engine/Plugins/PCG/Source/PCG/Private/Helpers/PCGHelpers.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// pcg.random_golden: the stream and seed functions against values computed
// independently from the original formulas.
#include <math.h>
#include <string.h>

#include "epic/random/random.hpp"
#include "test_support.hpp"

using namespace ages::pcg;

static uint32_t bits_of(float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    return u;
}

int main()
{
    struct Golden {
        int32_t seed;
        uint32_t hash;        // FNV-1a over the float bits of the first 1000 draws
        uint32_t draws[4];    // draws 1, 2, 3 and 1000
        int32_t final_state;  // after 1000 draws
    };
    const Golden golden[] = {
        {0, 0x708DE50Fu, {0x3E586588u, 0x3F1D6F24u, 0x3F750D3Cu, 0x3F5ACA32u}, -624282808},
        {1, 0xFF92BAABu, {0x3E8399CCu, 0x3EA3A7ACu, 0x3D8A4D70u, 0x3E9AB034u}, 1297619753},
        {42, 0xF617240Au, {0x3E063450u, 0x3E57D200u, 0x3F16F7DEu, 0x3F26123Eu}, -1508753870},
        {-12345, 0x85055F5Cu, {0x3F725702u, 0x3F11749Au, 0x3EAC9B08u, 0x3F3DB762u}, -1112055249},
        {2147483647, 0x8805CB3Fu, {0x3F2A65DEu, 0x3ED214E0u, 0x3EB1A198u, 0x3F683C4Au}, -398701721},
    };
    for (const Golden& g : golden) {
        RandomStream stream(g.seed);
        uint32_t hash = 2166136261u;
        for (int i = 0; i < 1000; ++i) {
            const float f = stream.frand();
            CHECK(f >= 0.0f && f < 1.0f);
            const uint32_t u = bits_of(f);
            if (i < 3) CHECK(u == g.draws[i]);
            if (i == 999) CHECK(u == g.draws[3]);
            for (int b = 0; b < 4; ++b) hash = (hash ^ ((u >> (8 * b)) & 0xFF)) * 16777619u;
        }
        CHECK(hash == g.hash);
        CHECK(static_cast<int32_t>(stream.state) == g.final_state);
    }

    CHECK(compute_seed(0) == 907633515);
    CHECK(compute_seed(1) == 1103947680);
    CHECK(compute_seed(-7) == -466565640);
    CHECK(compute_seed(0, 0) == 756404944);
    CHECK(compute_seed(12345, 7) == 1078594000);
    CHECK(compute_seed(-3, 100000) == 724146263);
    CHECK(compute_seed(0, 0, 0) == 907633527);
    CHECK(compute_seed(100, -200, 300) == -215191033);
    CHECK(compute_seed(INT32_MIN, INT32_MAX, 1) == 1035422733);

    CHECK(effective_node_seed(false, 5, 6) == 42);
    CHECK(effective_node_seed(true, 12345, 7) == 1078594000);
    CHECK(seed_from_position(v3(1.0, -2.0, 3.0), 0.01) == compute_seed(100, -200, 300));
    CHECK(seed_from_position(v3(0.019, -0.019, 0.0), 0.01) == compute_seed(1, -1, 0));  // truncation

    // Integer ranges stay inside their bounds and reach both ends.
    RandomStream r(99);
    int seen = 0;
    for (int i = 0; i < 1000; ++i) {
        const int32_t v = r.rand_range(-2, 2);
        CHECK(v >= -2 && v <= 2);
        seen |= 1 << (v + 2);
    }
    CHECK(seen == 31);
    for (int i = 0; i < 100; ++i) CHECK(fabs(length(r.unit_vector()) - 1.0) < 1e-9);

    puts("AGES-PASS pcg.random_golden");
    return 0;
}
