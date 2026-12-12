// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Metasound/Source/MetasoundGraphCore/Private/MetasoundDynamicOperatorAudioFade.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Only the fade-in over one block (EFadeState::FadingIn, Audio::ArrayFade 0 to 1),
//    applied in place to a new node's audio outputs instead of through a wrapping
//    operator with its own buffers.
#ifndef AGES_AG_EPIC_FADE_HPP
#define AGES_AG_EPIC_FADE_HPP

#include <stdint.h>

namespace ages {
namespace ag {

inline void fade_in(float* buffer, int32_t frames)
{
    const float delta = 1.0f / (float)frames;
    float gain = 0.0f;
    for (int32_t i = 0; i < frames; ++i) {
        buffer[i] *= gain;
        gain += delta;
    }
}

} // namespace ag
} // namespace ages

#endif
