// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/HairStrands/Source/HairStrandsCore/Private/GroomBuilder.cpp (HairInterpolationBuilder::ComputeSimpleMetric, SelectFinalGuides, root weighting)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The two nearest guide roots of a strand, optionally randomised, and their
// inverse-distance weights.
#include "ages/core/dmath.hpp"
#include "ages/epic/ages_hair_epic.h"

extern "C" void ages_hair_epic_select_guides(ages_vec3 strand_root, const ages_vec3* guide_roots, uint32_t guide_count,
                                             uint32_t flags, uint32_t random, ages_hair_interp* out)
{
    using namespace ages::dmath;
    float metric[2] = {3.402823466e38f, 3.402823466e38f};
    int32_t index[2] = {-1, -1};
    for (uint32_t g = 0u; g < guide_count; ++g) {
        const float m = distance(guide_roots[g], strand_root);
        if (m < metric[0]) {
            metric[1] = metric[0];
            index[1] = index[0];
            metric[0] = m;
            index[0] = (int32_t)g;
        } else if (m < metric[1]) {
            metric[1] = m;
            index[1] = (int32_t)g;
        }
    }
    if (index[0] < 0) {
        *out = ages_hair_interp{0u, 0u, 1.0f, 0u};
        return;
    }
    if (index[1] < 0) {
        index[1] = index[0];
        metric[1] = metric[0];
    }
    // Randomising makes some strands follow one guide twice or swap their order.
    uint32_t r0 = 0u, r1 = 1u;
    if (flags & AGES_HAIR_COOK_RANDOMIZE_GUIDES) {
        r0 = random & 1u;
        r1 = (random >> 1) & 1u;
    }
    if (flags & AGES_HAIR_COOK_UNIQUE_GUIDE) r1 = r0;
    int32_t g0 = index[r0], g1 = index[r1];
    float m0 = metric[r0], m1 = metric[r1];
    if (m0 > m1) {
        const int32_t g = g0;
        g0 = g1;
        g1 = g;
        const float m = m0;
        m0 = m1;
        m1 = m;
    }
    const float w0 = 1.0f / (m0 > 1.0e-4f ? m0 : 1.0e-4f);
    const float w1 = 1.0f / (m1 > 1.0e-4f ? m1 : 1.0e-4f);
    const float total = w0 + w1;
    out->guide0 = (uint32_t)g0;
    out->guide1 = (uint32_t)g1;
    out->weight0 = w0 / (total > 0.001f ? total : 0.001f);
    if (out->weight0 > 1.0f) out->weight0 = 1.0f;
    out->_pad0 = 0u;
}
