// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/AudioModulationSystem.cpp
//           Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundControlBusProxy.cpp
//           Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundControlBusMixProxy.cpp
//           Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundModulationPatchProxy.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - See modulation.cpp.
#ifndef AGES_AM_EPIC_MOD_MODULATION_HPP
#define AGES_AM_EPIC_MOD_MODULATION_HPP

#include "src/world.hpp"

namespace ages {
namespace am {

/* One control-rate update: generators, bus reset and generator mix, bus mixes,
 * patches. dt is in seconds. */
void world_evaluate(const ages_plugin_ctx* ctx, const Bank& bank, World& world, double dt);

/* Create or re-enable the instance of a bank mix. */
ages_result world_activate_mix(const Bank& bank, World& world, const ages_am_mix& mix);

MixState* world_find_mix(World& world, uint32_t mix_id, bool bus_override);
uint32_t world_bus_index(const World& world, uint32_t bus_id); /* kNone if unknown */

} // namespace am
} // namespace ages

#endif
