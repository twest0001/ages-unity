// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cue counting and events, shared by effect cues and cues_send. Track B owns the
// implementation (src/cues.cpp); abilities_stub.cpp has a working one until then.
#ifndef AGES_AB_IFACE_CUES_HPP
#define AGES_AB_IFACE_CUES_HPP

#include "iface_world.hpp"

namespace ages {
namespace ab {

// Values of AGES_AB_CUE_* (the definitions header is derived; own code cannot include it).
inline constexpr int32_t kCueOnActive = 0;
inline constexpr int32_t kCueWhileActive = 1;
inline constexpr int32_t kCueExecuted = 2;
inline constexpr int32_t kCueRemoved = 3;

struct CueParams {
    ages_ab_actor instigator;
    uint64_t causer;
    uint64_t handle;  // effect, or 0
    uint64_t asset;   // effect definition, or 0
    float raw_magnitude;
    float normalized_magnitude;
    float level;
    float ability_level;
    ages_vec3 location;
    ages_vec3 normal;
    int32_t predicted;
};

bool cue_add(World&, Actor&, uint32_t tag);     // true if the count went 0 -> 1: emit ON_ACTIVE
bool cue_remove(World&, Actor&, uint32_t tag);  // true if the count went 1 -> 0: emit REMOVED
void cue_emit(World&, Actor&, int32_t cue_event, uint32_t tag, const CueParams&);  // CUE event, handler index

}  // namespace ab
}  // namespace ages

#endif
