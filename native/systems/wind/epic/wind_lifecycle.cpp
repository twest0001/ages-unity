// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/DynamicWind/Shaders/DynamicWindReconcile.usf,
//           Engine/Plugins/Experimental/DynamicWind/Source/DynamicWind/Private/DynamicWindProvider.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The life of an instance's own track: kept while something reaches it, held
// for a grace period, then faded back to the shared track.
#include "ages/epic/ages_wind_sim.hpp"

#include "../src/wind_math.hpp"

namespace ages {
namespace wind {
namespace sim {

bool age_track(bool reached, float dt, float grace_s, float fade_s, float* inactive_s, float* fade_alpha)
{
    if (reached) {
        *inactive_s = 0.0f;
        *fade_alpha = 0.0f;
        return true;
    }
    *inactive_s += dt;
    if (!(*inactive_s > grace_s)) return true;
    *fade_alpha = fade_s > 0.0f ? *fade_alpha + dt / fade_s : 1.0f;
    return *fade_alpha < 1.0f;
}

}  // namespace sim
}  // namespace wind
}  // namespace ages
