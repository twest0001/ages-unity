// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/CommonUI/Source/CommonUI/Private/Input/{CommonBoundActionBar.cpp,UIActionRouterTypes.cpp}, Private/CommonUITypes.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The action bar and the glyph of an action. Changes: no widgets; one list of
// entries per player, sorted as the bar sorts its buttons.
#include "input_internal.hpp"

namespace ages {
namespace uiflow {
namespace {

struct Entry {
    ages_uiflow_bar_entry e;
    uint64_t seq;
};

// Non-back before back, then nav priority, then bind order.
bool before(const Entry& a, const Entry& b)
{
    const bool ab = (a.e.flags & AGES_UIFLOW_BAR_BACK) != 0, bb = (b.e.flags & AGES_UIFLOW_BAR_BACK) != 0;
    if (ab != bb) return bb;
    if (a.e.nav_priority != b.e.nav_priority) return a.e.nav_priority < b.e.nav_priority;
    return a.seq < b.seq;
}

}  // namespace

ages_result action_bar(Context& ctx, const Player& player, ages_uiflow_bar_entry* out, uint32_t capacity,
                       uint32_t* out_count)
{
    const Catalog* c = catalog_of(ctx, player.desc.catalog_id);
    if (!c) return AGES_OK;
    // Local scratch: this call is READ and may run beside other READ calls.
    Array<Candidate> list(ctx.host);
    Array<Entry> entries(ctx.host);
    if (!collect(ctx, player, list)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < list.size(); ++i) {
        const Binding* b = ctx.binding(list[i].binding);
        if (!b || !(b->desc.flags & AGES_UIFLOW_BIND_SHOW_IN_BAR)) continue;
        const ages_uiflow_action_def* a = c->action(b->desc.action_id);
        if (!a) continue;
        const ages_uiflow_key_def* key = shown_key(*c, *a, player.input.current_type, player.input.family_id);
        if (!key) continue;
        bool seen = false;
        for (uint32_t k = 0; k < entries.size() && !seen; ++k) seen = entries[k].e.action_id == a->action_id;
        if (seen) continue;
        Entry n{};
        n.seq = b->bind_seq;
        n.e.binding.id = list[i].binding;
        n.e.user = b->desc.user;
        n.e.action_id = a->action_id;
        n.e.display_id = b->desc.display_id ? b->desc.display_id : a->display_id;
        n.e.key_id = key->key_id;
        n.e.glyph_id = c->glyph_of(key->key_id, player.input.family_id);
        n.e.nav_priority = a->nav_priority;
        if (hold_time_of(*b, *key) > 0.0f) n.e.flags |= AGES_UIFLOW_BAR_HOLD;
        if (b->is_back || (a->flags & AGES_UIFLOW_ACTION_BACK)) n.e.flags |= AGES_UIFLOW_BAR_BACK;
        if (b->desc.flags & AGES_UIFLOW_BIND_PERSISTENT) n.e.flags |= AGES_UIFLOW_BAR_PERSISTENT;
        n.e.hold_progress = b->hold_progress;
        uint32_t at = 0;
        while (at < entries.size() && before(entries[at], n)) ++at;
        if (!entries.insert(at, n)) return AGES_ERR_OUT_OF_MEMORY;
    }
    *out_count = entries.size();
    for (uint32_t i = 0; i < entries.size() && i < capacity; ++i) out[i] = entries[i].e;
    return capacity < entries.size() ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result glyph(Context& ctx, const Player& player, uint32_t action_id, uint32_t* out_key_id,
                  uint32_t* out_glyph_id)
{
    const Catalog* c = catalog_of(ctx, player.desc.catalog_id);
    const ages_uiflow_action_def* a = c ? c->action(action_id) : nullptr;
    const ages_uiflow_key_def* key =
        a ? shown_key(*c, *a, player.input.current_type, player.input.family_id) : nullptr;
    if (!key) return AGES_ERR_NOT_FOUND;
    *out_key_id = key->key_id;
    *out_glyph_id = c->glyph_of(key->key_id, player.input.family_id);
    return AGES_OK;
}

void action_bar_flush(Context& ctx, Player& player)
{
    if (!player.bar_dirty) return;
    player.bar_dirty = 0;
    ages_uiflow_event e{};
    e.type = AGES_UIFLOW_EV_ACTION_BAR_CHANGED;
    e.user = player.desc.user;
    emit(ctx, player, e);
}

}  // namespace uiflow
}  // namespace ages
