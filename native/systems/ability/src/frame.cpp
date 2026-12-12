// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The frame: begin (MAIN), per-actor ranges, end (MAIN). DESIGN section 5.
#include "iface_abilities.hpp"
#include "iface_effects.hpp"
#include "iface_net.hpp"
#include "runtime.hpp"

namespace ages {
namespace ab {

ages_result frame_begin(World& w, float dt, uint32_t* out_ranges)
{
    if (w.in_frame) return AGES_ERR_STATE;
    if (!(dt >= 0.0f) || dt > 1e6f) return AGES_ERR_INVALID_ARG;
    w.in_frame = 1;
    w.frame_time = w.time + double(dt);
    ++w.frame_seq;
    // Cross-actor captures see the values as of the start of the frame.
    for (Actor* a : w.actors)
        if (a) effects_refresh_live_sources(w, *a);
    run_queue(w);
    w.in_range = 1;
    if (out_ranges) *out_ranges = w.actors.size();
    return AGES_OK;
}

ages_result frame_range(World& w, uint32_t begin, uint32_t end)
{
    if (!w.in_range) return AGES_ERR_STATE;
    if (begin > end || end > w.actors.size()) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = begin; i < end; ++i) {
        Actor* a = w.actors[i];
        if (!a) continue;
        effects_advance(w, *a, w.frame_time);
        a->next_due = abl_advance_actor(w, *a, w.frame_time);
    }
    return AGES_OK;
}

ages_result frame_end(World& w)
{
    if (!w.in_frame) return AGES_ERR_STATE;
    w.in_range = 0;
    // Merge the per-actor output in actor-id order.
    for (Actor* a : w.actors) {
        if (!a) continue;
        for (const ages_ab_event& e : a->events) {
            if (!w.events.push(e)) break;
            w.events.back().seq = w.event_seq++;
        }
        a->events.clear();
        for (const DeferredItem& item : a->deferred) w.queue.push(item);
        a->deferred.clear();
        effect_collect_freed(w, *a);
    }
    run_queue(w);
    w.time = w.frame_time;
    w.in_frame = 0;
    effects_collect(w);
    return AGES_OK;
}

}  // namespace ab
}  // namespace ages
