// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/HairStrands/Shaders/Private/NiagaraStaticCollisionConstraint.ush
//           (ComputeCollisionDatas, UpdateHardCollisionConstraint)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_hair_epic.h"

using namespace ages::dmath;

namespace {
float absf(float x) { return x < 0.0f ? -x : x; }
float minf(float a, float b) { return a < b ? a : b; }

float friction_factor(float tangent_speed, float static_friction, float kinetic_friction, float normal)
{
    if (tangent_speed < static_friction * normal) return 1.0f;
    if (kinetic_friction > 0.0f && tangent_speed > 0.0f) {
        return minf(kinetic_friction * normal / tangent_speed, 1.0f);
    }
    return 0.0f;
}
} // namespace

extern "C" int32_t ages_hair_epic_contact_response(ages_vec3 delta_position, ages_vec3 delta_velocity,
                                                   ages_vec3 normal, float penetration, float static_friction,
                                                   float kinetic_friction, int32_t is_projection,
                                                   ages_vec3* position)
{
    const float velocity_normal = dot(delta_velocity, normal);
    const float position_normal = dot(delta_position, normal) - penetration;
    if (!(position_normal < 0.0f)) return 0;

    const float normal_correction = is_projection ? position_normal : velocity_normal;
    const float normal_size = absf(normal_correction);

    const ages_vec3 tangent = sub(delta_velocity, scale(normal, velocity_normal));
    const float tangent_length = length(tangent);
    ages_vec3 tangent_a = tangent_length > 0.0f           ? scale(tangent, 1.0f / tangent_length)
                          : absf(normal.x - 1.0f) > 0.0f ? v3(1.0f, 0.0f, 0.0f)
                          : absf(normal.y - 1.0f) > 0.0f ? v3(0.0f, 1.0f, 0.0f)
                                                         : v3(0.0f, 0.0f, 1.0f);
    ages_vec3 tangent_b = cross(normal, tangent_a);
    tangent_a = cross(tangent_b, normal);
    tangent_a = normalize(tangent_a);
    tangent_b = normalize(tangent_b);

    const float speed_a = dot(delta_velocity, tangent_a);
    const float speed_b = dot(delta_velocity, tangent_b);
    const float alpha_a = friction_factor(absf(speed_a), static_friction, kinetic_friction, normal_size);
    const float alpha_b = friction_factor(absf(speed_b), static_friction, kinetic_friction, normal_size);

    const ages_vec3 correction = add(scale(normal, normal_correction),
                                     add(scale(tangent_a, alpha_a * speed_a), scale(tangent_b, alpha_b * speed_b)));
    *position = sub(*position, correction);
    return 1;
}
