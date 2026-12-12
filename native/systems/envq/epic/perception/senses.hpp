// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Classes/Perception/AISense.h, Classes/Perception/AIPerceptionSystem.h, Private/Perception/AIPerceptionSystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The event senses and the delayed stimuli (5.9 FDelayedStimulus).
#ifndef AGES_EPIC_ENVQ_PERCEPTION_SENSES_HPP
#define AGES_EPIC_ENVQ_PERCEPTION_SENSES_HPP

#include "ages/core/array.hpp"
#include "epic/perception/stimulus.hpp"

namespace ages {
namespace envq {

struct Perception;

struct DelayedStimulus {
    double timestamp = 0.0;  // delivery time
    uint64_t listener = 0;
    uint64_t source = 0;
    Stimulus stimulus;
};

// Run the first `count` pending sense events through their senses, in sense id
// order, and drop them.
void run_event_senses(Perception& p, uint32_t count);
// UAIPerceptionSystem::DeliverDelayedStimuli: everything due before p.now.
void deliver_delayed_stimuli(Perception& p);

}  // namespace envq
}  // namespace ages

#endif
