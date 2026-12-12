// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cue counting and CUE events, shared by effect cues and cues_send. A looping cue
// is counted per actor and tag, whatever added it, and the owner carries the tag
// once per count.
#include "iface_cues.hpp"

namespace ages {
namespace ab {

bool cue_add(World& w, Actor& a, uint32_t tag)
{
    for (CueCount& c : a.cues)
        if (c.tag == tag) {
            if (c.count < INT32_MAX) ++c.count;  // a loaded count can be anything positive
            actor_tags_add(w, a, tag, 1, true);
            return false;
        }
    if (!a.cues.push(CueCount{tag, 1})) return false;
    actor_tags_add(w, a, tag, 1, true);
    return true;
}

bool cue_remove(World& w, Actor& a, uint32_t tag)
{
    for (uint32_t i = 0; i < a.cues.size(); ++i) {
        if (a.cues[i].tag != tag) continue;
        const bool last = --a.cues[i].count <= 0;
        if (last) a.cues.remove_at(i);
        actor_tags_add(w, a, tag, -1, true);
        return last;
    }
    return false;
}

void cue_emit(World& w, Actor& a, int32_t cue_event, uint32_t tag, const CueParams& p)
{
    ages_ab_event e = make_event(a, AGES_AB_EV_CUE);
    e.other = p.instigator;
    e.tag = tag;
    e.i0 = cue_event;
    // Handler of this tag or of its nearest registered parent under the cue root.
    const Asset* routes = w.ctx->cue_routes;
    e.i1 = routes ? tags::cue_route_find(routes->blob + sizeof(ages_ab_asset_header),
                                         routes->size - sizeof(ages_ab_asset_header), tag)
                  : -1;
    e.i2 = p.predicted;
    e.handle = p.handle;
    e.asset = p.asset;
    e.user = p.causer;
    e.f0 = p.raw_magnitude;
    e.f1 = p.normalized_magnitude;
    e.f2 = p.level;
    e.f3 = p.ability_level;
    e.pos = p.location;
    e.normal = p.normal;
    emit(w, a, e);
}

}  // namespace ab
}  // namespace ages
