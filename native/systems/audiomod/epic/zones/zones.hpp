// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AudioGameplayVolumeSubsystem.cpp
//           Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AudioGameplayVolumeListener.cpp
//           Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AudioGameplayVolumeMutator.cpp
//           Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AttenuationVolumeComponent.cpp
//           Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/FilterVolumeComponent.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - See zones.cpp.
#ifndef AGES_AM_EPIC_ZONES_ZONES_HPP
#define AGES_AM_EPIC_ZONES_ZONES_HPP

#include <stdint.h>

#include "src/zone_state.hpp"

namespace ages {
namespace am {

constexpr uint32_t kZoneKinds = 5; /* bits 0..4 of ages_am_zone.payload */

/* What applies at one point. */
struct ZoneResolve {
    const ZoneRecord* top[kZoneKinds]; /* per payload kind, or null */
    uint32_t inside_count;
    uint32_t inside_ids[AGES_AM_MAX_INSIDE_IDS];
    ZoneSettings settings;
};

/* `zones` is sorted by id: among equal priorities the highest id wins. */
void zones_resolve(const ZoneRecord* zones, uint32_t count, const ages_vec3& position, const ages_vec3& up,
                   ZoneResolve& out);

void listener_zones_update(ListenerZones& listener, const ZoneSettings& settings, double dt);
float listener_zones_current(const ListenerZones& listener, uint32_t channel);

void source_zones_update(const ListenerZones& listener, const ZoneRecord* zones, uint32_t count,
                         const ages_vec3& position, const ages_vec3& up, ages_am_source_state& state);

} // namespace am
} // namespace ages

#endif
