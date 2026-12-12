// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/ChaosEditor/Source/FractureEditor/Private/FractureToolRadial.cpp
//           (the best-axis choice: Engine/Source/Runtime/Core/Public/Math/Vector.h, FindBestAxisVectors)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Differences from 5.9: the radial exponent is 1 and radial noise, angle offset
// and axial variability are 0 (their 5.9 defaults; the ABI has no field for
// them); there is no minimum ring spacing; per-point radial variability scales
// with the radius; angular noise comes from `jitter` (1 = half a spoke step);
// random numbers are ages::Rng.
#include "ages/epic/ages_destruct_epic.h"

#include "ages/core/dmath.hpp"

namespace ages::destruct::epic {

using namespace ages::dmath;

void radial_sites(ages_vec3 center, ages_vec3 axis, float radius, uint32_t radial_steps, uint32_t angular_steps,
                  float jitter, Rng& rng, ages_vec3* out, float* angle_offsets)
{
    constexpr float kTwoPi = 6.28318530717958647692f;
    const float angular_step = kTwoPi / float(angular_steps);

    const ages_vec3 up = normalize(axis);
    const float nx = __builtin_fabsf(up.x), ny = __builtin_fabsf(up.y), nz = __builtin_fabsf(up.z); // AGES-AXIS-OK: dominant axis
    const ages_vec3 seed_axis = (nz > nx && nz > ny) ? v3(1.0f, 0.0f, 0.0f) : v3(0.0f, 0.0f, 1.0f); // AGES-AXIS-OK: basis
    const ages_vec3 basis_x = normalize(sub(seed_axis, scale(up, dot(seed_axis, up))));
    const ages_vec3 basis_y = cross(basis_x, up);

    // One noise value per spoke, shared by every ring.
    for (uint32_t k = 0; k < angular_steps; ++k)
        angle_offsets[k] = (rng.next_float() * 2.0f - 1.0f) * jitter * 0.5f * angular_step;

    // Rings at half-step offsets (there is no site at the centre), the last at `radius`.
    const float ring_scale = radius / (float(radial_steps) - 0.5f);
    const float variability = 1e-5f * radius; // breaks exact co-circularity
    for (uint32_t i = 0; i < radial_steps; ++i) {
        const float ring = (float(i) + 0.5f) * ring_scale;
        float angle = 0.0f;
        for (uint32_t k = 0; k < angular_steps; ++k, angle += angular_step) {
            float s, c;
            sincos(angle + angle_offsets[k], &s, &c);
            const float r = ring + rng.next_float() * variability;
            *out++ = add(center, scale(add(scale(basis_x, c), scale(basis_y, s)), r));
        }
    }
}

} // namespace ages::destruct::epic
