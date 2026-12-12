// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Link records and what happens to agents when a link goes away.
#include <string.h>

#include "nav_world.hpp"

namespace ages {
namespace nav {

namespace {

// Agents waiting at or crossing `link` replan.
void lose_link(World& w, ages_nav_link link)
{
    for (uint32_t i = 0; i < w.agents.size(); ++i) {
        const ages_nav_agent id = {w.agents.id_at(i)};
        Agent& a = w.agent_data[w.agents.index_at(i)];
        if (a.link.id != link.id) continue;
        push_event(a, id, AGES_NAV_EVENT_LINK_LOST, link, a.link_start, a.link_end, a.params.user_data);
        release_link(w, a);
        if (a.bits & kHasMove) {
            a.bits |= kPathPending;
            a.follow.status = AGES_NAV_STATUS_WAITING;
        }
    }
}

}  // namespace

ages_result link_add(World& w, const ages_nav_link_desc* desc, ages_nav_link* out)
{
    if (!desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    if (desc->version != AGES_NAV_STRUCT_VERSION) return AGES_ERR_VERSION;
    if (!finite(desc->start) || !finite(desc->end) || !(desc->radius_m > 0.0f && desc->radius_m <= 100.0f) ||
        desc->area >= AGES_NAV_MAX_AREAS || desc->area == AGES_NAV_AREA_NONE)
        return AGES_ERR_INVALID_ARG;
    if (w.frame_open || w.links.size() >= w.desc.max_links) return AGES_ERR_STATE;
    const uint64_t id = w.links.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    if (index >= w.link_data.size() && !w.link_data.resize(index + 1)) {
        w.links.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    Link& l = w.link_data[index];
    memset(&l, 0, sizeof(l));
    l.desc = *desc;
    l.desc.size = sizeof(l.desc);
    l.enabled = 1;
    out->id = id;
    return AGES_OK;
}

ages_result link_remove(World& w, ages_nav_link link)
{
    if (w.frame_open) return AGES_ERR_STATE;
    if (!w.link(link)) return AGES_ERR_INVALID_HANDLE;
    lose_link(w, link);
    w.links.free(link.id);
    return AGES_OK;
}

ages_result link_set_enabled(World& w, ages_nav_link link, uint32_t enabled)
{
    if (w.frame_open) return AGES_ERR_STATE;
    Link* l = w.link(link);
    if (!l) return AGES_ERR_INVALID_HANDLE;
    if (l->enabled && !enabled) lose_link(w, link);
    l->enabled = enabled ? 1u : 0u;
    return AGES_OK;
}

}  // namespace nav
}  // namespace ages
