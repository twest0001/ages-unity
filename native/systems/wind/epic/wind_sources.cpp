// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/WindDirectionalSource.cpp,
//           Engine/Source/Runtime/Renderer/Private/RendererScene.cpp,
//           Engine/Source/Runtime/Engine/Public/SceneProxies/WindSourceSceneProxy.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Accumulation of directional and point wind sources at one position.
#include "ages/epic/ages_wind_sim.hpp"

#include "../src/wind_math.hpp"

namespace ages {
namespace wind {
namespace sim {

using namespace ages::dmath;

void add_source(const ages_wind_source_desc& source, ages_vec3 position, bool directional_only, SourceSum* sum)
{
    if (source.enabled == 0u || !(source.strength > 0.0f)) return;

    ages_vec3 direction;
    float falloff = 1.0f;
    float weight = source.strength;
    if (source.type == AGES_WIND_SOURCE_DIRECTIONAL) {
        direction = normalize(source.direction);
    } else {
        if (directional_only || !(source.radius > 0.0f)) return;
        const ages_vec3 delta = sub(position, source.position);
        const float distance = length(delta);
        if (!(distance <= source.radius)) return;
        const float x = distance / source.radius;
        falloff = fmax2(1.0f - x * x, 0.0f);
        direction = distance > 0.0f ? scale(delta, 1.0f / distance) : v3(0.0f, 0.0f, 0.0f);
        weight = (source.radius - distance) / source.radius * source.strength;
    }
    sum->speed_mps += source.speed_mps * falloff * weight;
    sum->min_gust += source.min_gust * falloff * weight;
    sum->max_gust += source.max_gust * falloff * weight;
    sum->direction = add(sum->direction, scale(direction, weight));
    sum->weight += weight;
}

void resolve_sources(const SourceSum& sum, ages_vec3 fallback, ages_vec3* direction, float* speed_mps,
                     float* min_gust, float* max_gust)
{
    if (!(sum.weight > 0.0f)) {
        *direction = fallback;
        *speed_mps = 0.0f;
        *min_gust = 0.0f;
        *max_gust = 0.0f;
        return;
    }
    const float inv = 1.0f / sum.weight;
    *direction = normalize(sum.direction, fallback);
    *speed_mps = sum.speed_mps * inv;
    *min_gust = sum.min_gust * inv;
    *max_gust = sum.max_gust * inv;
}

}  // namespace sim
}  // namespace wind
}  // namespace ages
