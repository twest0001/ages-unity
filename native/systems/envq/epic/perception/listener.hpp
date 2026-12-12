// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Classes/Perception/AIPerceptionTypes.h, Private/Perception/AIPerceptionTypes.cpp (FPerceptionListener), Private/Perception/AISense.cpp (config constructors)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// A registered listener (5.9 FPerceptionListener) and its resolved sense
// configs. Changes: a library handle instead of the component; the host sets the
// view point (5.9 GetActorEyesViewPoint), else the body's pose is used; zero
// config fields take DESIGN section 4.6 defaults, in centimetres scaled to host
// units.
#ifndef AGES_EPIC_ENVQ_PERCEPTION_LISTENER_HPP
#define AGES_EPIC_ENVQ_PERCEPTION_LISTENER_HPP

#include "epic/perception/memory.hpp"
#include "src/space.hpp"

namespace ages {
namespace envq {

struct Listener {
    uint64_t handle = 0;
    uint64_t body = 0;
    uint32_t team = AGES_ENVQ_NO_TEAM;
    uint32_t has_view = 0;  // listeners_set_view was called
    ages_vec3 eye = {0.0f, 0.0f, 0.0f};  // CachedLocation
    ages_vec3 dir = {0.0f, 0.0f, 0.0f};  // CachedDirection; space.forward until set
    ages_envq_listener_config config = {};  // resolved
    ListenerMemory memory;

    bool has_sense(int32_t sense) const { return sense >= 0 && sense < kSenseCount && config.senses[sense].enabled != 0; }
};

// Copy `in` with every defaulted field filled.
inline ages_envq_listener_config resolve_listener_config(const ages_envq_listener_config& in, const Units& units)
{
    ages_envq_listener_config c = in;
    c.size = sizeof(c);
    c.version = AGES_ENVQ_LISTENER_CONFIG_VERSION;
    if (c.dominant_sense < 0 || c.dominant_sense >= kSenseCount) c.dominant_sense = -1;
    for (int32_t i = 0; i < kSenseCount; ++i) {
        ages_envq_sense_config& s = c.senses[i];
        s._pad0 = 0;
        s.enabled = s.enabled ? 1u : 0u;
        s.affiliation &= AGES_ENVQ_DETECT_ALL;
        if (!(s.max_age > 0.0f)) s.max_age = 0.0f;  // never expires
        if (!(s.range > 0.0f)) s.range = (i == AGES_ENVQ_SENSE_SIGHT || i == AGES_ENVQ_SENSE_HEARING) ? units.cm(3000.0f) : 0.0f;
    }
    ages_envq_sense_config& sight = c.senses[AGES_ENVQ_SENSE_SIGHT];
    if (!(sight.lose_range > 0.0f)) sight.lose_range = units.cm(3500.0f);
    if (sight.lose_range < sight.range) sight.lose_range = sight.range;
    if (!(sight.peripheral_half_angle > 0.0f)) sight.peripheral_half_angle = 1.57079632679f;
    if (sight.peripheral_half_angle > 3.14159265359f) sight.peripheral_half_angle = 3.14159265359f;
    if (!(sight.auto_success_range > 0.0f)) sight.auto_success_range = -1.0f;
    if (!(sight.backward_offset == sight.backward_offset)) sight.backward_offset = 0.0f;
    if (!(sight.near_clip_radius > 0.0f)) sight.near_clip_radius = 0.0f;
    return c;
}

// Copy the resolved config into the memory (5.9 GetMaxAge: 0 = NeverHappenedAge).
inline void apply_listener_config(Listener& l)
{
    for (int32_t i = 0; i < kSenseCount; ++i)
        l.memory.max_age[i] = l.config.senses[i].max_age > 0.0f ? l.config.senses[i].max_age : kNeverHappenedAge;
    l.memory.dominant_sense = l.config.dominant_sense;
    l.memory.flags = l.config.flags;
    l.memory.team = l.team;
}

}  // namespace envq
}  // namespace ages

#endif
