// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Event records and the deferred-work queue.
#include "iface_abilities.hpp"
#include "iface_effects.hpp"
#include "iface_net.hpp"
#include "runtime.hpp"

namespace ages {
namespace ab {

namespace {
constexpr uint32_t kCascadeCap = 64;  // deferred items per actor per drain
}

ages_ab_event make_event(const Actor& a, int32_t kind)
{
    ages_ab_event e = {};
    e.kind = kind;
    e.actor.id = a.handle;
    e.user = a.user;
    return e;
}

void emit(World& w, Actor& a, const ages_ab_event& e)
{
    if (w.in_range) {
        a.events.push(e);
        return;
    }
    if (!w.events.push(e)) return;
    w.events.back().seq = w.event_seq++;
}

void defer(World& w, Actor& a, const DeferredItem& item)
{
    if (w.in_range) a.deferred.push(item);
    else w.queue.push(item);
}

void run_queue(World& w)
{
    // Items may queue more items; they run in the order they were queued.
    for (uint32_t i = 0; i < w.queue.size(); ++i) {
        const DeferredItem item = w.queue[i];  // the array may grow under us
        Actor* a = actor_from(w, item.actor);
        if (!a) continue;
        if (++a->cascade > kCascadeCap) {
            if (a->cascade == kCascadeCap + 1)
                logf(*w.ctx, AGES_LOG_ERROR, "actor %llu: deferred work cascade cut off",
                     static_cast<unsigned long long>(a->handle));
            continue;
        }
        if (item.kind >= kDeferNetBase) net_run_deferred(w, *a, item);
        else if (item.kind >= kDeferAbilityBase) abl_run_deferred(w, *a, item);
        else effects_run_deferred(w, *a, item);
    }
    for (const DeferredItem& item : w.queue)
        if (Actor* a = actor_from(w, item.actor)) a->cascade = 0;
    w.queue.clear();
}

}  // namespace ab
}  // namespace ages
