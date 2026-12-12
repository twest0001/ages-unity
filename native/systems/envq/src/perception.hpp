// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One world's perception state: the listener pool, the senses' queues and the
// event queue. The behaviour lives in epic/perception/.
#ifndef AGES_ENVQ_PERCEPTION_HPP
#define AGES_ENVQ_PERCEPTION_HPP

#include "ages/core/handle_pool.hpp"
#include "epic/perception/listener.hpp"
#include "epic/perception/senses.hpp"
#include "epic/perception/sight.hpp"
#include "world.hpp"

namespace ages {
namespace envq {

struct Perception {
    World* world = nullptr;
    Host host;
    HandlePool pool;
    Array<Listener*> slots;      // by pool index, null when free
    Array<Listener*> listeners;  // live, in handle order (ascending slot)
    SightSense sight;
    Array<ages_envq_sense_event> events_in;  // pushed, not yet sensed
    Array<DelayedStimulus> delayed;          // sorted by delivery time
    Array<ages_envq_perception_event> events_out;
    double now = 0.0;
    float aging = 0.0f;  // time since the last aging pass
    uint32_t in_update = 0;
    uint32_t events_in_update = 0;  // events_in seen by this update

    Listener* find_listener(uint64_t handle) const
    {
        return pool.valid(handle) ? slots[HandlePool::index(handle)] : nullptr;
    }
    bool rebuild_listener_list();
    MemoryEnv memory_env();
};

}  // namespace envq
}  // namespace ages

#endif
