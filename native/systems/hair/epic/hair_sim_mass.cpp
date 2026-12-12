// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/HairStrands/Shaders/Private/NiagaraDataInterfaceHairStrandsTemplate.ush (ComputeNodeMass),
//           NiagaraHookeSpringMaterial.ush (ResetStretchSpringMaterial)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_hair_epic.h"

namespace {
const float kPi = 3.14159265358979323846f;
}

// point_count counts solver nodes: node 0 is the virtual node behind the root,
// node 1 the root. The strand has point_count - 2 edges.
extern "C" float ages_hair_epic_node_mass(float density_g_cm3, float thickness_cm, float strand_length_cm,
                                          uint32_t point_count, uint32_t point)
{
    if (point_count < 3u) return 0.0f;
    const uint32_t reduced = point_count - 1u;
    const float coord_scale = 1.0f / (float)(reduced - 1u);
    const uint32_t local = point > 0u ? point - 1u : 0u;
    const float edge_scale = (local == 0u || local == reduced - 1u) ? 0.5f : 1.0f;
    const float edge_length = strand_length_cm * coord_scale;
    const float radius = 0.5f * thickness_cm;
    return density_g_cm3 * edge_length * edge_scale * kPi * radius * radius;
}

extern "C" void ages_hair_epic_spring_setup(float young_cgs, float thickness_cm, float rest_length_cm, float dt,
                                            float damping, float inv_mass_sum, float* out_compliance,
                                            float* out_weight)
{
    *out_compliance = 0.0f;
    *out_weight = 0.0f;
    const float denominator = young_cgs * kPi * thickness_cm * rest_length_cm * thickness_cm * dt * dt;
    if (!(denominator > 0.0f) || !(rest_length_cm > 0.0f)) return;
    const float compliance = 4.0f / denominator;
    const float sum_inverse_mass = inv_mass_sum / (rest_length_cm * rest_length_cm);
    const float schur = (1.0f + damping / dt) * sum_inverse_mass + compliance;
    *out_compliance = compliance;
    *out_weight = schur != 0.0f ? 1.0f / schur : 0.0f;
}
