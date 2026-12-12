// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Soundscape/Source/SoundScape/Private/SoundscapeColor.cpp
//           Engine/Plugins/Runtime/Soundscape/Source/SoundScape/Private/SoundScapePalette.cpp
//           Engine/Plugins/Runtime/Soundscape/Source/SoundScape/Private/SoundscapeSubsystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - See ambience.cpp.
#ifndef AGES_AM_EPIC_AMBIENCE_AMBIENCE_HPP
#define AGES_AM_EPIC_AMBIENCE_AMBIENCE_HPP

#include "src/world.hpp"

namespace ages {
namespace am {

/* Duration limits, then every layer whose timer ran out. Commands are queued in
 * a.commands. `space` supplies the up axis and the unit scale. */
void ambience_tick(const Bank& bank, AmbienceState& a, const ages_space& space, const ages_am_listener& listener,
                   double dt);

/* Start the entries of `palette`. Nothing happens if it already plays. */
ages_result ambience_start(const Bank& bank, AmbienceState& a, const ages_am_palette& palette);

/* Stop one palette or AGES_AM_ALL: layers go, voices get FADE_OUT. */
ages_result ambience_stop(AmbienceState& a, uint32_t palette_id);

} // namespace am
} // namespace ages

#endif
