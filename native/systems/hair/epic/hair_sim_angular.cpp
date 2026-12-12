// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/HairStrands/Shaders/Private/NiagaraAngularSpringMaterial.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Bishop material frames and the angular spring. A frame's local z axis is the
// tangent of edge (i, i + 1); this is a frame convention, not a world axis.
#include "ages/core/dmath.hpp"
#include "ages/epic/ages_hair_epic.h"
#include "src/hair_math.hpp"

using namespace ages::dmath;

namespace {

void update_angular(const ages_hair_epic_guide* guide, uint32_t i, ages_vec3 rest_direction, float rest_length,
                    float dt, float damping, float compliance, float weight, bool project, ages_vec3* multiplier)
{
    if (!(rest_length > 0.0f)) return;
    const ages_vec3 edge = sub(guide->position[i], guide->position[i - 1u]);
    const ages_vec3 delta_velocity =
        scale(sub(edge, sub(guide->previous[i], guide->previous[i - 1u])), 1.0f / dt);
    const ages_vec3 target = quat_rotate(guide->orientation[i - 2u], rest_direction);

    const ages_vec3 error = add(add(scale(sub(edge, target), 1.0f / rest_length), scale(*multiplier, compliance)),
                                scale(delta_velocity, damping / rest_length));
    const ages_vec3 delta_lambda = scale(error, -weight);
    *multiplier = add(*multiplier, delta_lambda);

    const ages_vec3 position_delta = scale(delta_lambda, 1.0f / rest_length);
    guide->position[i] = add(guide->position[i], scale(position_delta, guide->inv_mass[i]));
    if (!project) {
        guide->position[i - 1u] = sub(guide->position[i - 1u], scale(position_delta, guide->inv_mass[i - 1u]));
    }
}

} // namespace

extern "C" void ages_hair_epic_material_frames_compute(const ages_hair_epic_guide* guide)
{
    if (guide->count < 3u) return;
    ages_quat q = guide->orientation[0];
    ages_vec3 next = normalize(sub(guide->position[1], guide->position[0]));
    for (uint32_t edge = 1u; edge < guide->count - 1u; ++edge) {
        const ages_vec3 prev = next;
        next = normalize(sub(guide->position[edge + 1u], guide->position[edge]));
        q = quat_normalize(quat_mul(ages::hair::quat_between(prev, next), q));
        guide->orientation[edge] = q;
    }
}

extern "C" void ages_hair_epic_material_frames_update(const ages_hair_epic_guide* guide)
{
    for (uint32_t i = 1u; i + 1u < guide->count; ++i) {
        const ages_quat q = guide->orientation[i];
        const ages_vec3 prev = quat_rotate(q, v3(0.0f, 0.0f, 1.0f));
        const ages_vec3 next = normalize(sub(guide->position[i + 1u], guide->position[i]));
        guide->orientation[i] = quat_normalize(quat_mul(ages::hair::quat_between(prev, next), q));
    }
}

extern "C" void ages_hair_epic_angular_solve(const ages_hair_epic_guide* guide, const ages_vec3* rest_direction,
                                             const float* rest_length_cm, float dt, float damping,
                                             const float* compliance, const float* weight, ages_vec3* multipliers)
{
    if (!(dt > 0.0f)) return;
    for (uint32_t colour = 0u; colour < 2u; ++colour) { // odd nodes first, then even
        for (uint32_t i = 2u; i < guide->count; ++i) {
            if ((i & 1u) == colour) continue;
            update_angular(guide, i, rest_direction[i], rest_length_cm[i], dt, damping, compliance[i], weight[i],
                           false, &multipliers[i]);
        }
    }
}

extern "C" void ages_hair_epic_angular_project(const ages_hair_epic_guide* guide, const ages_vec3* rest_direction,
                                               const float* rest_length_cm, float young_cgs, float thickness_cm,
                                               float dt)
{
    if (!(dt > 0.0f)) return;
    for (uint32_t i = 2u; i < guide->count; ++i) {
        float compliance = 0.0f, weight = 0.0f;
        ages_vec3 multiplier = v3(0.0f, 0.0f, 0.0f);
        ages_hair_epic_spring_setup(young_cgs, thickness_cm, rest_length_cm[i], dt, 0.0f, guide->inv_mass[i],
                                    &compliance, &weight);
        update_angular(guide, i, rest_direction[i], rest_length_cm[i], dt, 0.0f, compliance, weight, true,
                       &multiplier);
    }
}
