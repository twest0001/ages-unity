// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/HairStrands/Shaders/Private/NiagaraHookeSpringMaterial.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Distance springs spanning 1 (stretch), 2 (bend) or 3 (twist) nodes.
#include "ages/core/dmath.hpp"
#include "ages/epic/ages_hair_epic.h"

using namespace ages::dmath;

namespace {

// Moves node i, and node i - span unless projecting.
void update_spring(const ages_hair_epic_guide* guide, uint32_t i, uint32_t span, float rest_length, float dt,
                   float damping, float compliance, float weight, bool project, float* multiplier)
{
    if (!(rest_length > 0.0f)) return;
    const uint32_t p = i - span;
    ages_vec3 edge = sub(guide->position[i], guide->position[p]);
    const ages_vec3 delta_velocity = scale(sub(edge, sub(guide->previous[i], guide->previous[p])), 1.0f / dt);
    const float edge_length = length(edge);
    if (!(edge_length > 1e-12f)) return;
    edge = scale(edge, 1.0f / edge_length);

    const float delta_lambda = -((edge_length - rest_length) / rest_length + *multiplier * compliance +
                                 damping * dot(edge, delta_velocity) / rest_length) * weight;
    *multiplier += delta_lambda;

    const ages_vec3 position_delta = scale(edge, delta_lambda / rest_length);
    guide->position[i] = add(guide->position[i], scale(position_delta, guide->inv_mass[i]));
    if (!project) {
        guide->position[p] = sub(guide->position[p], scale(position_delta, guide->inv_mass[p]));
    }
}

// First node with a constraint: stretch and bend start at 2, twist at 3.
uint32_t first_node(uint32_t span) { return span < 3u ? 2u : 3u; }

} // namespace

extern "C" void ages_hair_epic_spring_solve(const ages_hair_epic_guide* guide, uint32_t span,
                                            const float* rest_length_cm, float dt, float damping,
                                            const float* compliance, const float* weight, float* multipliers)
{
    if (span < 1u || span > 3u || !(dt > 0.0f)) return;
    // Two colours, as the original solves them in parallel: (i / span) even, then odd.
    for (uint32_t colour = 0u; colour < 2u; ++colour) {
        for (uint32_t i = first_node(span); i < guide->count; ++i) {
            if (((i / span) & 1u) != colour) continue;
            update_spring(guide, i, span, rest_length_cm[i], dt, damping, compliance[i], weight[i], false,
                          &multipliers[i]);
        }
    }
}

extern "C" void ages_hair_epic_spring_project(const ages_hair_epic_guide* guide, uint32_t span,
                                              const float* rest_length_cm, float young_cgs, float thickness_cm,
                                              float dt)
{
    if (span < 1u || span > 3u || !(dt > 0.0f)) return;
    for (uint32_t i = first_node(span); i < guide->count; ++i) {
        float compliance = 0.0f, weight = 0.0f, multiplier = 0.0f;
        ages_hair_epic_spring_setup(young_cgs, thickness_cm, rest_length_cm[i], dt, 0.0f, guide->inv_mass[i],
                                    &compliance, &weight);
        update_spring(guide, i, span, rest_length_cm[i], dt, 0.0f, compliance, weight, true, &multiplier);
    }
}
