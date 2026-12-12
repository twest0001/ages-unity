// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Water/Source/Runtime/Private/WaterBodyComponent.cpp, Engine/Plugins/Experimental/Water/Source/Runtime/Private/WaterBodyTypes.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
#include "src/water_core.h"

#include "ages/core/dmath.hpp"

namespace ages {
namespace water {

// UWaterBodyComponent::QueryWaterInfoClosestToWorldLocation and
// GetWaveInfoAtPosition. Upstream's baked shallow water simulation is left out;
// landscape heights are the host's terrain grid.
void evaluate_body(const Frame& frame, const ages_vec3& position, const BodyHit& hit, double time,
                   uint32_t query_flags, ages_water_sample& out)
{
    const bool excluded = hit.excluded != 0;
    const bool ocean = hit.type == AGES_WATER_BODY_OCEAN;

    // In an exclusion volume the water plane is forced to the query location,
    // so the immersion is zero.
    const float plane = excluded ? hit.point_height : hit.plane_height;
    ages_vec3 normal = hit.plane_normal;

    float depth;
    float attenuation = 1.0f;
    if (ocean || hit.type == AGES_WATER_BODY_LAKE) {
        depth = 0.0f;
        bool valid = hit.has_terrain != 0;
        if (valid) {
            depth = plane - hit.terrain_height;
            if (depth < 0.0f && ocean) attenuation = 0.0f; // no waves under the terrain
        }
        if (!valid || depth < 0.0f) {
            // CVarWaterOceanFallbackDepth, or the depth on the lake spline.
            depth = ocean ? hit.ocean_fallback_depth : (hit.spline_depth > 0.0f ? hit.spline_depth : hit.fixed_depth);
        }
    } else {
        depth = hit.spline_depth; // rivers: always from the spline
    }
    if (!(depth > 0.0f)) depth = 0.0f;

    float height = 0.0f;
    if ((query_flags & AGES_WATER_QUERY_WAVES) && hit.has_waves && !excluded) {
        attenuation *= wave_attenuation(depth, hit.target_wave_mask_depth);
        if (attenuation > 0.0f) {
            const float x = dmath::dot(position, frame.forward), y = dmath::dot(position, frame.right);
            const bool simple = (query_flags & AGES_WATER_QUERY_SIMPLE_WAVES) != 0;
            float n[3];
            const float wave = wave_height(hit.waves, x, y, time, simple, n);
            if (!simple) {
                const ages_vec3 computed = dmath::add(
                    dmath::add(dmath::scale(frame.forward, n[0]), dmath::scale(frame.right, n[1])),
                    dmath::scale(frame.up, n[2]));
                // Upstream keeps the plain lerp; it is normalised here.
                normal = dmath::normalize(dmath::lerp(normal, computed, attenuation), normal);
            }
            height = wave * attenuation;
        }
    }

    const float surface = plane + height;
    out.immersion = surface - hit.point_height;
    out.surface_position = dmath::add(position, dmath::scale(frame.up, surface - hit.point_height));
    out.depth = depth + height;
    out.normal = normal;
    out.wave_height = height;
    out.velocity = excluded ? dmath::v3(0.0f, 0.0f, 0.0f) : hit.flow;
    out.plane_height = plane;
    out.flags = AGES_WATER_SAMPLE_HAS_BODY;
    if (excluded) out.flags |= AGES_WATER_SAMPLE_EXCLUDED;
    else if (out.immersion > 0.0f) out.flags |= AGES_WATER_SAMPLE_IN_WATER;
}

} // namespace water
} // namespace ages
