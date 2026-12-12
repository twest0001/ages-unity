// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundGraphCore/Public/MetasoundOperatorSettings.h
//           Engine/Plugins/Runtime/Metasound/Source/MetasoundGraphCore/Private/MetasoundOperatorSettings.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: see settings.cpp.
#ifndef AGES_AG_EPIC_SETTINGS_HPP
#define AGES_AG_EPIC_SETTINGS_HPP

#include <stdint.h>

namespace ages {
namespace ag {

// Frames per block for a sample rate and a target block rate (blocks per second).
int32_t block_frames_for(int32_t sample_rate, float target_block_rate);

} // namespace ag
} // namespace ages

#endif
