// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/HairStrands/Source/HairStrandsCore/Private/GroomAssetPhysics.cpp, Public/GroomAssetPhysics.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Defaults of the groom physics asset, in the units of ages_hair_params.
#include "ages/core/dmath.hpp"
#include "ages/epic/ages_hair_epic.h"

extern "C" void ages_hair_epic_default_params(const ages_space* space, ages_hair_params* out)
{
    *out = ages_hair_params{};
    out->size    = (uint32_t)sizeof(ages_hair_params);
    out->version = AGES_HAIR_PARAMS_VERSION;
    out->solver  = AGES_HAIR_SOLVER_SPRINGS; // original default: angular springs
    out->flags   = AGES_HAIR_PARAM_SOLVE_STRETCH | AGES_HAIR_PARAM_SOLVE_BEND |
                   AGES_HAIR_PARAM_SOLVE_COLLISION | AGES_HAIR_PARAM_PROJECT_COLLISION |
                   AGES_HAIR_PARAM_LOCAL_SPACE;
    out->steps_per_second    = 120u; // 5 sub-steps at the original's 24 solver frames per second
    out->max_steps_per_frame = 8u;   // AGES
    out->iterations          = 5u;
    const float g = 9.81f;
    out->gravity_m_s2[0] = -space->up.x * g;
    out->gravity_m_s2[1] = -space->up.y * g;
    out->gravity_m_s2[2] = -space->up.z * g;
    out->air_drag               = 0.1f;
    out->linear_velocity_scale  = 1.0f;
    out->angular_velocity_scale = 1.0f;
    out->teleport_distance_m    = 0.5f;  // 50 cm
    out->stretch_damping        = 0.005f;
    out->bend_damping           = 0.005f;
    out->stretch_stiffness_gpa  = 1.0f;
    out->bend_stiffness_gpa     = 0.01f;
    out->static_friction        = 0.1f;
    out->kinetic_friction       = 0.1f;
    out->collision_radius_mm    = 1.0f;  // 0.1 cm
    out->thickness_mm           = 0.1f;  // 0.01 cm
    out->density_g_cm3          = 1.0f;
    out->viscosity              = 1.0f;
    out->gravity_preloading     = 0.0f;
    out->viscosity_grid         = 30u;
    for (uint32_t i = 0; i < AGES_HAIR_CURVE_SAMPLES; ++i) {
        const float u = (float)i / (float)(AGES_HAIR_CURVE_SAMPLES - 1u);
        out->bend_scale[i]      = 1.0f;
        out->stretch_scale[i]   = 1.0f;
        out->radius_scale[i]    = 1.0f + (0.1f - 1.0f) * u; // two keys 1 -> 0.1; sampled linearly here
        out->thickness_scale[i] = 1.0f;
    }
}
