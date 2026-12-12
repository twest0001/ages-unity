// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Classes/Perception/AIPerceptionComponent.h, Private/Perception/AIPerceptionComponent.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// A listener's memory (5.9 UAIPerceptionComponent: PerceptualData,
// FActorPerceptionInfo, StimuliToProcess). Changes: actors are entity ids; the
// map is an array in ascending entity id order (deterministic iteration);
// delegates become ages_envq_perception_event rows; senses that need to know
// about forgetting are told through MemoryEnv::forgetting; MaxActiveAge is
// already resolved (0 = never) when it arrives here.
#ifndef AGES_EPIC_ENVQ_PERCEPTION_MEMORY_HPP
#define AGES_EPIC_ENVQ_PERCEPTION_MEMORY_HPP

#include "ages/core/array.hpp"
#include "epic/perception/stimulus.hpp"

namespace ages {
namespace envq {

// FActorPerceptionInfo.
struct PerceivedInfo {
    uint64_t entity = 0;
    int32_t dominant_sense = -1;
    uint8_t hostile = 0;
    uint8_t friendly = 0;
    uint16_t pad = 0;
    Stimulus stimuli[kSenseCount];

    bool has_known_stimulus() const;                 // HasAnyKnownStimulus
    bool has_current_stimulus() const;               // HasAnyCurrentStimulus
    bool has_known_stimulus_of(int32_t sense) const; // HasKnownStimulusOfSense
    bool sense_active(int32_t sense) const;          // IsSenseActive
    // GetLastStimulusLocation: successful stimuli first, the dominant sense wins.
    ages_vec3 last_stimulus_location(float* out_age) const;
};

struct PendingStimulus {  // FStimulusToProcess
    uint64_t source = 0;
    Stimulus stimulus;
};

struct ListenerMemory {
    uint64_t listener = 0;  // handle, copied into events
    uint64_t user = 0;      // copied into events
    uint32_t team = AGES_ENVQ_NO_TEAM;
    int32_t dominant_sense = -1;
    uint32_t flags = 0;  // AGES_ENVQ_LISTENER_*
    float max_age[kSenseCount] = {};
    Array<PerceivedInfo> perceived;  // ascending entity id
    Array<PendingStimulus> to_process;
    Array<uint64_t> to_forget;  // scratch for process_stimuli

    void init(Host host)
    {
        perceived.init(host);
        to_process.init(host);
        to_forget.init(host);
    }
};

// What the memory reads from outside.
struct MemoryEnv {
    void* user = nullptr;
    // False if the entity is gone (5.9: the actor no longer resolves).
    bool (*entity_team)(void* user, uint64_t entity, uint32_t* out_team) = nullptr;
    int32_t (*attitude)(void* user, uint32_t team_a, uint32_t team_b) = nullptr;
    // Senses that need notification on forgetting (UAISense::OnListenerForgetsActor).
    void (*forgetting)(void* user, uint64_t listener, uint64_t entity) = nullptr;
    Array<ages_envq_perception_event>* events = nullptr;
};

// Index of `entity` in memory.perceived; *out_insert receives the sorted
// position when it is absent. UINT32_MAX if absent.
uint32_t find_perceived(const ListenerMemory& memory, uint64_t entity, uint32_t* out_insert = nullptr);

// UAIPerceptionComponent::RegisterStimulus: queue it with the sense's max age.
bool register_stimulus(ListenerMemory& memory, uint64_t source, const Stimulus& stimulus);
// UAIPerceptionComponent::ProcessStimuli: store the queued stimuli, forget stale
// entities, emit UPDATED events.
void process_stimuli(ListenerMemory& memory, const MemoryEnv& env);
// UAIPerceptionComponent::AgeStimuli. True if a stimulus expired (and was queued).
bool age_stimuli(ListenerMemory& memory, float amount);
// ForgetActor / ForgetAll: emit FORGOTTEN events.
void forget_entity(ListenerMemory& memory, uint64_t entity, const MemoryEnv& env);
void forget_all(ListenerMemory& memory, const MemoryEnv& env);

// An event (or a listener_known row) for one stimulus of one entity.
ages_envq_perception_event stimulus_event(int32_t kind, const ListenerMemory& memory, const PerceivedInfo& info,
                                          const Stimulus& stimulus, int32_t sense);

}  // namespace envq
}  // namespace ages

#endif
