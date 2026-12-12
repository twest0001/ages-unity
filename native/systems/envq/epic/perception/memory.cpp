// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Private/Perception/AIPerceptionComponent.cpp, Classes/Perception/AIPerceptionComponent.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// See memory.hpp. UpdatedActors / OnPerceptionUpdated (the per-update summary
// delegate) is not ported: the host gets one UPDATED event per stimulus, the
// order OnTargetPerceptionUpdated fires in.

#include "epic/perception/memory.hpp"

namespace ages {
namespace envq {

bool PerceivedInfo::has_known_stimulus() const
{
    for (const Stimulus& s : stimuli)
        if (s.is_valid() && (s.sensed || !s.expired)) return true;
    return false;
}

bool PerceivedInfo::has_current_stimulus() const
{
    for (const Stimulus& s : stimuli)
        if (s.is_valid() && s.sensed && !s.expired) return true;
    return false;
}

bool PerceivedInfo::has_known_stimulus_of(int32_t sense) const
{
    return sense >= 0 && sense < kSenseCount && stimuli[sense].is_valid() && !stimuli[sense].expired;
}

bool PerceivedInfo::sense_active(int32_t sense) const
{
    return sense >= 0 && sense < kSenseCount && stimuli[sense].is_active();
}

ages_vec3 PerceivedInfo::last_stimulus_location(float* out_age) const
{
    ages_vec3 location = invalid_location();
    float best_age = FLT_MAX;
    bool best_sensed = false;
    for (int32_t sense = 0; sense < kSenseCount; ++sense) {
        const float age = stimuli[sense].get_age();
        const bool sensed = stimuli[sense].sensed != 0;
        if (age >= 0.0f &&
            (age < best_age || (!best_sensed && sensed) || (sense == dominant_sense && sensed))) {
            best_age = age;
            location = stimuli[sense].location;
            best_sensed = sensed;
            if (sense == dominant_sense && sensed) break;
        }
    }
    if (out_age) *out_age = best_age;
    return location;
}

uint32_t find_perceived(const ListenerMemory& memory, uint64_t entity, uint32_t* out_insert)
{
    uint32_t lo = 0, hi = memory.perceived.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (memory.perceived[mid].entity < entity) lo = mid + 1;
        else hi = mid;
    }
    if (out_insert) *out_insert = lo;
    return lo < memory.perceived.size() && memory.perceived[lo].entity == entity ? lo : UINT32_MAX;
}

bool register_stimulus(ListenerMemory& memory, uint64_t source, const Stimulus& stimulus)
{
    if (stimulus.type < 0 || stimulus.type >= kSenseCount) return true;
    PendingStimulus pending;
    pending.source = source;
    pending.stimulus = stimulus;
    pending.stimulus.expiration_age = memory.max_age[stimulus.type];
    return memory.to_process.push(pending);
}

ages_envq_perception_event stimulus_event(int32_t kind, const ListenerMemory& memory, const PerceivedInfo& info,
                                          const Stimulus& stimulus, int32_t sense)
{
    ages_envq_perception_event e = {};
    e.kind = kind;
    e.sense = sense;
    e.listener.id = memory.listener;
    e.entity = info.entity;
    e.stimulus_location = stimulus.location;
    e.strength = stimulus.strength;
    e.receiver_location = stimulus.receiver;
    e.age = stimulus.get_age();
    e.tag = stimulus.tag;
    if (stimulus.sensed) e.flags |= AGES_ENVQ_STIM_SENSED;
    if (stimulus.expired) e.flags |= AGES_ENVQ_STIM_EXPIRED;
    if (info.hostile) e.flags |= AGES_ENVQ_STIM_HOSTILE;
    if (info.friendly) e.flags |= AGES_ENVQ_STIM_FRIENDLY;
    if (sense >= 0 && info.dominant_sense == sense) e.flags |= AGES_ENVQ_STIM_DOMINANT;
    e.listener_user = memory.user;
    return e;
}

// ConditionallyStoreSuccessfulStimulus: replace if younger or stronger.
static void store_successful(Stimulus& store, const Stimulus& incoming)
{
    if (incoming.get_age() <= store.get_age() || store.strength < incoming.strength) store = incoming;
}

void process_stimuli(ListenerMemory& memory, const MemoryEnv& env)
{
    const uint32_t count = memory.to_process.size();
    if (count == 0) return;

    // Entities to forget once every stimulus is in (5.9 ActorsToForget).
    memory.to_forget.clear();

    for (uint32_t i = 0; i < count; ++i) {
        const PendingStimulus sourced = memory.to_process[i];
        uint32_t insert_at = 0;
        uint32_t index = find_perceived(memory, sourced.source, &insert_at);

        if (index == UINT32_MAX) {
            // A failed perception of an entity the listener knows nothing about.
            if (!sourced.stimulus.sensed) continue;
            uint32_t source_team = AGES_ENVQ_NO_TEAM;
            if (!env.entity_team(env.user, sourced.source, &source_team)) continue;

            PerceivedInfo info;
            info.entity = sourced.source;
            info.dominant_sense = memory.dominant_sense;
            const int32_t attitude = env.attitude(env.user, memory.team, source_team);
            info.hostile = attitude == AGES_ENVQ_ATTITUDE_HOSTILE ? 1 : 0;
            info.friendly = !info.hostile && attitude == AGES_ENVQ_ATTITUDE_FRIENDLY ? 1 : 0;
            if (!memory.perceived.insert(insert_at, info)) continue;
            index = insert_at;
        }

        PerceivedInfo& info = memory.perceived[index];
        Stimulus& store = info.stimuli[sourced.stimulus.type];
        const bool info_updated = !sourced.stimulus.notify_on_change || sourced.stimulus.sensed != store.sensed;

        if (sourced.stimulus.sensed) {
            store_successful(store, sourced.stimulus);
        } else if (!store.expired) {
            if (info_updated) {
                store.mark_no_longer_sensed();
                store.age = 0.0f;
            }
        } else if ((memory.flags & AGES_ENVQ_LISTENER_FORGET_STALE) && !info.has_current_stimulus()) {
            memory.to_forget.push(info.entity);
        }

        if (info_updated && env.events)
            env.events->push(stimulus_event(AGES_ENVQ_PERCEPT_UPDATED, memory, info, store, sourced.stimulus.type));
    }
    memory.to_process.clear();

    for (uint64_t entity : memory.to_forget) forget_entity(memory, entity, env);
}

bool age_stimuli(ListenerMemory& memory, float amount)
{
    bool expired_any = false;
    for (PerceivedInfo& info : memory.perceived) {
        for (Stimulus& s : info.stimuli) {
            // Age it; if it was active (or notifies on change) and just expired, report that.
            if (!s.age_by(amount) && (s.is_active() || s.notify_on_change) && !s.expired) {
                s.mark_expired();
                register_stimulus(memory, info.entity, s);
                expired_any = true;
            }
        }
    }
    return expired_any;
}

void forget_entity(ListenerMemory& memory, uint64_t entity, const MemoryEnv& env)
{
    if (memory.perceived.empty()) return;
    if (env.forgetting) env.forgetting(env.user, memory.listener, entity);
    const uint32_t index = find_perceived(memory, entity);
    if (index == UINT32_MAX) return;
    if (env.events) {
        ages_envq_perception_event e = {};
        e.kind = AGES_ENVQ_PERCEPT_FORGOTTEN;
        e.sense = -1;
        e.listener.id = memory.listener;
        e.entity = entity;
        if (memory.perceived[index].hostile) e.flags |= AGES_ENVQ_STIM_HOSTILE;
        if (memory.perceived[index].friendly) e.flags |= AGES_ENVQ_STIM_FRIENDLY;
        e.listener_user = memory.user;
        env.events->push(e);
    }
    memory.perceived.remove_at(index);
}

void forget_all(ListenerMemory& memory, const MemoryEnv& env)
{
    while (!memory.perceived.empty()) forget_entity(memory, memory.perceived[0].entity, env);
}

}  // namespace envq
}  // namespace ages
