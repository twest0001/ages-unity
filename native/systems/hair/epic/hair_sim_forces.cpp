// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/HairStrands/Shaders/Private/NiagaraStrandsExternalForce.ush,
//           NiagaraDataInterfaceHairStrandsTemplate.ush (AdvectNodePosition)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_hair_epic.h"

using namespace ages::dmath;

namespace {
const float kPiF = 3.14159265358979323846f;
// Air, converted from 1 kg/m^3 and 1e-5 Pa s. The original's comment states the
// same SI values; the values its module graphs pass are not in the source tree.
const float kAirDensity = 1.0e-3f;   // g/cm^3
// 1e-5 Pa s. The original's comment gives that value as 1e-6 g/(cm s), which is a
// unit slip; the value its module passes is in an asset the source does not include.
const float kAirViscosity = 1.0e-4f; // g/(cm s)
float absf(float x) { return x < 0.0f ? -x : x; }
} // namespace

extern "C" void ages_hair_epic_air_drag(float air_drag, ages_vec3 air_velocity, float thickness_cm,
                                        ages_vec3 tangent_edge, ages_vec3 velocity, ages_vec3* out_force,
                                        ages_vec3* out_gradient)
{
    const ages_vec3 delta = sub(velocity, air_velocity);
    const float speed = length(delta);
    float aligned = 0.0f, tangent_length = 0.0f;
    if (speed > 1e-6f) {
        tangent_length = length(tangent_edge);
        aligned = absf(dot(normalize(tangent_edge), delta) / speed);
    }
    const float diameter = thickness_cm * (1.0f - aligned) + tangent_length * aligned;
    const float area = diameter * thickness_cm;
    const float linear = 3.0f * kPiF * diameter * kAirViscosity * air_drag;
    const float quadratic = 0.5f * kAirDensity * area * air_drag;
    const float coefficient = linear + quadratic * speed;

    *out_force = scale(delta, -coefficient);
    ages_vec3 gradient = v3(-coefficient, -coefficient, -coefficient);
    if (speed > 1e-6f) {
        gradient = sub(gradient, scale(mul(delta, delta), quadratic / speed));
    }
    *out_gradient = gradient;
}

extern "C" void ages_hair_epic_advect(float mass, ages_vec3 force, ages_vec3 force_gradient, float dt,
                                      const ages_hair_epic_local_motion* motion, ages_vec3* velocity,
                                      ages_vec3* position)
{
    if (!(mass > 0.0f) || !(dt > 0.0f)) return;
    const float m = mass / dt;
    const ages_vec3 inverse = v3(1.0f / (m - force_gradient.x), 1.0f / (m - force_gradient.y),
                                 1.0f / (m - force_gradient.z));
    const ages_vec3 v = *velocity;
    ages_vec3 next = add(v, mul(inverse, force));
    if (motion) {
        const ages_vec3 w = motion->angular_velocity;
        const ages_vec3 p = *position;
        const ages_vec3 rotation = add(cross(motion->angular_acceleration, p),
                                       add(scale(cross(w, v), 2.0f), cross(w, cross(w, p))));
        next = sub(next, scale(add(motion->linear_acceleration, rotation), dt));
    }
    *velocity = next;
    *position = add(*position, scale(next, dt));
}
