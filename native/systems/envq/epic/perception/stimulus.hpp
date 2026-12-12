// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Classes/Perception/AIPerceptionTypes.h, Private/Perception/AIPerceptionTypes.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// One stimulus (5.9 FAIStimulus) and the affiliation filter
// (FAISenseAffiliationFilter). Changes: no UObject; the sense id is
// AGES_ENVQ_SENSE_* (-1 = none); the notify type comes from the sense id (only
// sight notifies on change, as in 5.9's sense constructors).
#ifndef AGES_EPIC_ENVQ_PERCEPTION_STIMULUS_HPP
#define AGES_EPIC_ENVQ_PERCEPTION_STIMULUS_HPP

#include <float.h>
#include <stdint.h>

#include "ages/ages_envq.h"
#include "epic/include/ages/epic/ages_envq_defs.h"  // source-relative: needs no extra include path

namespace ages {
namespace envq {

constexpr float kNeverHappenedAge = FLT_MAX;  // FAIStimulus::NeverHappenedAge
constexpr int32_t kSenseCount = AGES_ENVQ_SENSE_COUNT;

// FAISystem::InvalidLocation.
inline ages_vec3 invalid_location() { return ages_vec3{FLT_MAX, FLT_MAX, FLT_MAX}; }

// UAISense::WantsUpdateOnlyOnPerceptionValueChange.
inline bool sense_notifies_on_change(int32_t sense) { return sense == AGES_ENVQ_SENSE_SIGHT; }

struct Stimulus {
    float age = kNeverHappenedAge;
    float expiration_age = kNeverHappenedAge;
    float strength = -1.0f;
    ages_vec3 location = {FLT_MAX, FLT_MAX, FLT_MAX};
    ages_vec3 receiver = {FLT_MAX, FLT_MAX, FLT_MAX};
    uint32_t tag = 0;
    int32_t type = -1;
    uint8_t notify_on_change = 0;
    uint8_t sensed = 0;
    uint8_t expired = 0;
    uint8_t pad = 0;

    float get_age() const { return strength > 0.0f ? age : kNeverHappenedAge; }
    // False once the stimulus is past its expiration age.
    bool age_by(float amount)
    {
        age += amount;
        return age < expiration_age;
    }
    void mark_no_longer_sensed() { sensed = 0; }
    void mark_expired()
    {
        expired = 1;
        mark_no_longer_sensed();
    }
    bool is_valid() const { return type >= 0 && get_age() < kNeverHappenedAge; }
    bool is_active() const { return sensed != 0 && is_valid(); }
};

// FAIStimulus's recommended constructor: age 0, strength -1 when sensing failed.
inline Stimulus make_stimulus(int32_t sense, float strength, ages_vec3 location, ages_vec3 receiver, bool succeeded = true,
                              uint32_t tag = 0)
{
    Stimulus s;
    s.age = 0.0f;
    s.strength = succeeded ? strength : -1.0f;
    s.location = location;
    s.receiver = receiver;
    s.tag = tag;
    s.type = sense;
    s.notify_on_change = sense_notifies_on_change(sense) ? 1 : 0;
    s.sensed = succeeded ? 1 : 0;
    return s;
}

// FAISenseAffiliationFilter::ShouldSenseTeam: `attitude` is AGES_ENVQ_ATTITUDE_*
// of the listener towards the other side, `flags` AGES_ENVQ_DETECT_*.
inline bool should_sense_team(int32_t attitude, uint32_t flags)
{
    return flags == AGES_ENVQ_DETECT_ALL || (attitude >= 0 && attitude < 3 && ((1u << attitude) & flags) != 0);
}

}  // namespace envq
}  // namespace ages

#endif
