// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Classes/Perception/AISense_Sight.h, Private/Perception/AISense_Sight.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The sight sense (5.9 UAISense_Sight): one query per (listener, target), an
// in-range list sorted by score each update and an out-of-range list walked
// round-robin. Changes: line of sight is one batch of host requests per update
// (5.9's async trace path), applied in update_end; a trace budget replaces the
// clock time slice; ages count perception updates; ties in score are broken by
// (listener, target).
#ifndef AGES_EPIC_ENVQ_PERCEPTION_SIGHT_HPP
#define AGES_EPIC_ENVQ_PERCEPTION_SIGHT_HPP

#include "ages/core/array.hpp"
#include "epic/perception/stimulus.hpp"

namespace ages {
namespace envq {

struct World;
struct Perception;
struct Listener;

struct SightQuery {  // FAISightQuery
    uint64_t listener = 0;
    uint64_t target = 0;
    uint64_t processed = 0;  // update counter when last processed
    float score = 0.0f;
    float importance = 0.0f;
    ages_vec3 last_seen = {FLT_MAX, FLT_MAX, FLT_MAX};
    uint32_t last_result = 0;
};

struct PendingSight {  // an unanswered line-of-sight request; index = request index
    SightQuery query;
    ages_vec3 target_pos = {0.0f, 0.0f, 0.0f};
    uint32_t visit = 0;
    uint32_t in_range = 0;
    uint32_t dead = 0;
    uint32_t pad = 0;
};

struct SightStimulus {  // staged until update_end, in visit order
    uint64_t listener = 0;
    uint64_t target = 0;
    Stimulus stimulus;
    uint32_t visit = 0;
};

struct SightSense {
    Array<SightQuery> in_range;
    Array<SightQuery> out_of_range;
    Array<PendingSight> pending;
    Array<SightStimulus> staged;
    Array<SightStimulus> merged;  // scratch
    Array<uint64_t> targets;      // sight sources, ascending id
    uint32_t next_out_of_range = 0;
    uint32_t out_of_range_dirty = 0;
    uint64_t updates = 0;

    void init(Host host)
    {
        in_range.init(host);
        out_of_range.init(host);
        pending.init(host);
        staged.init(host);
        merged.init(host);
        targets.init(host);
    }
};

// FAIPerceptionSystem entity hooks (RegisterSource / UnregisterSource).
void sight_register_target(Perception& p, uint64_t entity);
void sight_remove_target(Perception& p, uint64_t entity);
// OnNewListener / OnListenerUpdate / OnListenerConfigUpdated: rebuild this
// listener's queries, keeping what it currently sees.
void sight_rebuild_listener(Perception& p, const Listener& listener);
void sight_remove_listener(Perception& p, uint64_t listener);
// OnListenerForgetsActor.
void sight_forget(Perception& p, uint64_t listener, uint64_t target);

// Update, first half: writes at most `max_requests` requests, returns the count.
uint32_t sight_begin(Perception& p, ages_envq_los_request* out_requests, uint32_t max_requests);
// Update, second half: apply `results` (null = drop the checks) and register
// this update's sight stimuli with their listeners.
void sight_end(Perception& p, const ages_envq_los_result* results);

}  // namespace envq
}  // namespace ages

#endif
