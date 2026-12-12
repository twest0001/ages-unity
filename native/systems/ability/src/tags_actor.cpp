// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Tag counts on actors and the reactions to their changes.
#include "iface_abilities.hpp"
#include "iface_effects.hpp"
#include "iface_net.hpp"
#include "runtime.hpp"

namespace ages {
namespace ab {

namespace {

constexpr uint32_t kReactionRounds = 16;

// Records a loose delta; counts clamp at zero. Returns the delta applied.
int32_t record_loose(Array<TagCount>& list, uint32_t tag, int32_t delta)
{
    uint32_t at = 0;
    while (at < list.size() && list[at].tag < tag) ++at;
    if (at == list.size() || list[at].tag != tag) {
        if (delta <= 0 || !list.insert(at, TagCount{tag, delta})) return 0;
        return delta;
    }
    if (int64_t(list[at].count) + delta <= 0) delta = -list[at].count;
    else if (int64_t(list[at].count) + delta > INT32_MAX) delta = INT32_MAX - list[at].count;
    list[at].count += delta;
    if (!list[at].count) list.remove_at(at);
    return delta;
}

}  // namespace

void actor_tags_add(World& w, Actor& a, uint32_t tag, int32_t delta, bool loose)
{
    if (!tag || !delta) return;
    if (loose) delta = record_loose(a.loose, tag, delta);
    if (!delta) return;
    const uint32_t first = a.changes.size();
    a.tags.update(w.ctx->dict, tag, delta, a.changes);
    for (uint32_t i = first; i < a.changes.size(); ++i) {
        const tags::CountChange& c = a.changes[i];
        if (c.old_count == c.new_count) continue;
        if (!(w.desc.flags & AGES_AB_WORLD_EVENTS_ALL_TAGS) && !watched(w, a, AGES_AB_WATCH_TAG, c.tag)) continue;
        ages_ab_event e = make_event(a, AGES_AB_EV_TAG_CHANGED);
        e.tag = c.tag;
        e.i0 = c.new_count;
        e.i1 = c.old_count;
        emit(w, a, e);
    }
    net_mark_dirty(w, a);
}

void actor_blocked_add(World& w, Actor& a, uint32_t tag, int32_t delta, bool loose)
{
    if (!tag || !delta) return;
    if (loose) delta = record_loose(a.blocked_loose, tag, delta);
    if (!delta) return;
    Array<tags::CountChange>& scratch = a.changes_work;
    const uint32_t first = scratch.size();
    a.blocked.update(w.ctx->dict, tag, delta, scratch);
    scratch.resize(first);  // blocked tags have no listeners
    net_mark_dirty(w, a);
}

void actor_tags_process(World& w, Actor& a)
{
    if (a.processing_tags) return;  // the outer call drains the queue
    a.processing_tags = 1;
    Array<tags::CountChange> batch(w.host, AGES_MEM_TEMP);
    for (uint32_t round = 0; round < kReactionRounds && !a.changes.empty(); ++round) {
        // Only counts that crossed zero matter to requirements and triggers.
        uint32_t significant = 0;
        for (const tags::CountChange& c : a.changes)
            if ((c.old_count == 0) != (c.new_count == 0)) a.changes[significant++] = c;
        a.changes.resize(significant);
        if (!significant) break;
        batch.swap(a.changes);
        a.changes.clear();
        effects_tags_changed(w, a, batch.data(), batch.size());
        abl_on_tags_changed(w, a, batch.data(), batch.size());
        // Qualification of aggregator mods depends on the target's tags.
        for (const AggMod& m : a.mods) attr_mark_dirty(a, m.column);
        attr_flush(w, a, 0);
        batch.clear();
    }
    a.changes.clear();
    a.processing_tags = 0;
}

uint32_t sorted_ids(const ages_tag_set& set, uint32_t out[AGES_TAG_SET_MAX])
{
    uint32_t n = 0;
    const uint32_t count = set.count < AGES_TAG_SET_MAX ? set.count : AGES_TAG_SET_MAX;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t tag = set.ids[i];
        uint32_t at = 0;
        while (at < n && out[at] < tag) ++at;
        if (!tag || (at < n && out[at] == tag)) continue;
        for (uint32_t k = n; k > at; --k) out[k] = out[k - 1];
        out[at] = tag;
        ++n;
    }
    return n;
}

}  // namespace ab
}  // namespace ages
