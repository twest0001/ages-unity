// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Private/Perception/AISense_Hearing.cpp, AISense_Touch.cpp, AISense_Damage.cpp, AISense_Team.cpp, AISense_Prediction.cpp, AISense_Blueprint.cpp, AIPerceptionSystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Hearing, touch, damage, team, prediction and the host sense (5.9
// UAISense_Blueprint, event path only). Changes: events arrive as
// ages_envq_sense_event rows; no line-of-sight hearing.

#include "src/perception.hpp"

#include "ages/core/dmath.hpp"

namespace ages {
namespace envq {

namespace {

// FAISystem::IsValidLocation.
bool valid_location(ages_vec3 v)
{
    const auto ok = [](float f) { return f > -FLT_MAX && f < FLT_MAX; };
    return ok(v.x) && ok(v.y) && ok(v.z);  // AGES-AXIS-OK: all components, no axis meaning
}

bool should_sense(const Perception& p, const Listener& l, int32_t sense, uint32_t other_team)
{
    return should_sense_team(world_attitude(*p.world, l.team, other_team), l.config.senses[sense].affiliation);
}

void queue_delayed(Perception& p, double timestamp, uint64_t listener, uint64_t source, const Stimulus& stimulus)
{
    DelayedStimulus d;
    d.timestamp = timestamp;
    d.listener = listener;
    d.source = source;
    d.stimulus = stimulus;
    // Sorted by delivery time; equal times keep arrival order.
    uint32_t at = p.delayed.size();
    while (at > 0 && p.delayed[at - 1].timestamp > timestamp) --at;
    p.delayed.insert(at, d);
}

// UAISense_Hearing::Update.
void hear(Perception& p, uint32_t count)
{
    const float speed = world_desc(*p.world).speed_of_sound;
    for (uint32_t li = 0; li < p.listeners.size(); ++li) {
        const Listener& l = *p.listeners[li];
        if (!l.has_sense(AGES_ENVQ_SENSE_HEARING)) continue;
        const float range = l.config.senses[AGES_ENVQ_SENSE_HEARING].range;
        for (uint32_t i = 0; i < count; ++i) {
            const ages_envq_sense_event& e = p.events_in[i];
            if (e.kind != AGES_ENVQ_SENSE_EVENT_NOISE) continue;
            ages_vec3 where = e.location;
            if (!valid_location(where)) {
                const Entity* source = world_entity_find(*p.world, e.instigator);
                if (!source) continue;
                where = source->pos;
            }
            const float loudness = e.strength > 0.0f ? e.strength : 0.0f;
            const float dist_sq = dmath::distance_sq(where, l.eye);
            if (dist_sq > range * range * (loudness * loudness)) continue;
            if (e.range > 0.0f && dist_sq > (e.range * loudness) * (e.range * loudness)) continue;
            if (!should_sense(p, l, AGES_ENVQ_SENSE_HEARING, e.team)) continue;
            const float delay = speed > 0.0f ? dmath::sqrt(dist_sq) / speed : 0.0f;
            queue_delayed(p, p.now + delay, l.handle, e.instigator,
                          make_stimulus(AGES_ENVQ_SENSE_HEARING, loudness, where, l.eye, true, e.tag));
        }
    }
}

// UAISense_Team::Update.
void hear_team(Perception& p, uint32_t count)
{
    for (uint32_t li = 0; li < p.listeners.size(); ++li) {
        Listener& l = *p.listeners[li];
        if (!l.has_sense(AGES_ENVQ_SENSE_TEAM)) continue;
        for (uint32_t i = 0; i < count; ++i) {
            const ages_envq_sense_event& e = p.events_in[i];
            if (e.kind != AGES_ENVQ_SENSE_EVENT_TEAM || l.team != e.team) continue;
            if (dmath::distance_sq(e.location2, l.eye) > e.range * e.range) continue;
            Stimulus s = make_stimulus(AGES_ENVQ_SENSE_TEAM, e.strength, e.location, e.location2);
            s.age = e.age;
            register_stimulus(l.memory, e.instigator, s);
        }
    }
}

// The senses whose events name their listener.
void run_directed(Perception& p, uint32_t count, int32_t kind)
{
    for (uint32_t i = 0; i < count; ++i) {
        const ages_envq_sense_event& e = p.events_in[i];
        if (e.kind != kind) continue;
        Listener* l = p.find_listener(e.listener.id);
        if (!l) continue;
        if (kind == AGES_ENVQ_SENSE_EVENT_TOUCH) {
            if (!l->has_sense(AGES_ENVQ_SENSE_TOUCH) || !should_sense(p, *l, AGES_ENVQ_SENSE_TOUCH, e.team)) continue;
            register_stimulus(l->memory, e.instigator,
                              make_stimulus(AGES_ENVQ_SENSE_TOUCH, 1.0f, e.location, e.location));
        } else if (kind == AGES_ENVQ_SENSE_EVENT_DAMAGE) {
            if (!l->has_sense(AGES_ENVQ_SENSE_DAMAGE)) continue;
            // FAIDamageEvent::Compile: either location stands in for the other.
            ages_vec3 where = e.location, hit = e.location2;
            const bool where_ok = valid_location(where), hit_ok = valid_location(hit);
            if (where_ok && !hit_ok) hit = where;
            else if (hit_ok && !where_ok) where = hit;
            else if (!where_ok) {
                const Entity* body = world_entity_find(*p.world, l->body);
                where = hit = body ? body->pos : l->eye;
            }
            register_stimulus(l->memory, e.instigator,
                              make_stimulus(AGES_ENVQ_SENSE_DAMAGE, e.strength, where, hit, true, e.tag));
        } else if (kind == AGES_ENVQ_SENSE_EVENT_PREDICTION) {
            const Entity* target = world_entity_find(*p.world, e.instigator);
            if (!target || !l->has_sense(AGES_ENVQ_SENSE_PREDICTION)) continue;
            const ages_vec3 predicted = dmath::add(target->pos, dmath::scale(target->velocity, e.range));
            register_stimulus(l->memory, e.instigator, make_stimulus(AGES_ENVQ_SENSE_PREDICTION, 1.0f, predicted, l->eye));
        } else {
            const int32_t sense = e.sense >= 0 && e.sense < kSenseCount ? e.sense : AGES_ENVQ_SENSE_HOST;
            if (!l->has_sense(sense)) continue;
            register_stimulus(l->memory, e.instigator,
                              make_stimulus(sense, e.strength, e.location, e.location2,
                                            (e.flags & AGES_ENVQ_SENSE_EVENT_FAILED) == 0, e.tag));
        }
    }
}

}  // namespace

void run_event_senses(Perception& p, uint32_t count)
{
    if (count > p.events_in.size()) count = p.events_in.size();
    if (count == 0) return;
    hear(p, count);
    run_directed(p, count, AGES_ENVQ_SENSE_EVENT_TOUCH);
    run_directed(p, count, AGES_ENVQ_SENSE_EVENT_DAMAGE);
    hear_team(p, count);
    run_directed(p, count, AGES_ENVQ_SENSE_EVENT_PREDICTION);
    run_directed(p, count, AGES_ENVQ_SENSE_EVENT_HOST);
    const uint32_t rest = p.events_in.size() - count;
    for (uint32_t i = 0; i < rest; ++i) p.events_in[i] = p.events_in[count + i];
    p.events_in.resize(rest);
}

void deliver_delayed_stimuli(Perception& p)
{
    uint32_t n = 0;
    while (n < p.delayed.size() && p.delayed[n].timestamp < p.now) {
        Listener* l = p.find_listener(p.delayed[n].listener);
        if (l) register_stimulus(l->memory, p.delayed[n].source, p.delayed[n].stimulus);
        ++n;
    }
    const uint32_t rest = p.delayed.size() - n;
    for (uint32_t i = 0; i < rest; ++i) p.delayed[i] = p.delayed[n + i];
    p.delayed.resize(rest);
}

}  // namespace envq
}  // namespace ages
