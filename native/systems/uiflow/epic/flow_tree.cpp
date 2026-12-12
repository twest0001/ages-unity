// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/CommonUI/Source/CommonUI/Private/{CommonActivatableWidget.cpp,Input/UIActionRouterTypes.cpp,Input/CommonUIActionRouterBase.cpp}
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The tree of activatable screens: activation, nesting, which screen is the
// active root and the leaf, and the input config that follows from them.
#include <string.h>

#include "flow_internal.hpp"

namespace ages {
namespace uiflow {
namespace {

bool is_active(Context& ctx, uint64_t id)
{
    const Screen* s = id ? ctx.screen(id) : nullptr;
    return s && s->active != 0;
}

bool has_flag(Context& ctx, uint64_t id, uint32_t flag)
{
    const Screen* s = id ? ctx.screen(id) : nullptr;
    return s && (s->desc.flags & flag) != 0;
}

// True if a sorts in front of b among siblings. activation_seq is unique.
bool in_front(const Screen& a, const Screen& b)
{
    if (a.desc.priority != b.desc.priority) return a.desc.priority > b.desc.priority;
    return a.activation_seq > b.activation_seq;
}

// The front-most active child of `parent` that comes after `previous` in
// front-to-back order (0 = start), skipping children with any of `skip_flags`.
uint64_t next_child(Context& ctx, const Player& player, uint64_t parent, uint64_t previous, uint32_t skip_flags)
{
    const Screen* limit = previous ? ctx.screen(previous) : nullptr;
    uint64_t best = 0;
    for (uint32_t i = 0; i < player.screens.size(); ++i) {
        const Screen* s = ctx.screen(player.screens[i]);
        if (!s || s->parent != parent || !s->active || (s->desc.flags & skip_flags)) continue;
        if (limit && !in_front(*limit, *s)) continue;
        if (!best || in_front(*s, *ctx.screen(best))) best = player.screens[i];
    }
    return best;
}

bool visit(Context& ctx, const Player& player, uint64_t node, uint32_t depth, Array<uint64_t>& out)
{
    if (depth < AGES_UIFLOW_MAX_DEPTH) {
        for (uint64_t c = next_child(ctx, player, node, 0, 0); c; c = next_child(ctx, player, node, c, 0)) {
            if (!visit(ctx, player, c, depth + 1, out)) return false;
        }
    }
    return out.push(node);
}

// Number of screens from `id` up to its topmost ancestor, id included.
uint32_t depth_of(Context& ctx, uint64_t id)
{
    uint32_t depth = 0;
    while (id && depth <= AGES_UIFLOW_MAX_DEPTH) {
        const Screen* s = ctx.screen(id);
        if (!s) break;
        ++depth;
        id = s->parent;
    }
    return depth;
}

// Number of levels in the subtree rooted at `id`.
uint32_t height_of(Context& ctx, const Player& player, uint64_t id, uint32_t guard)
{
    uint32_t below = 0;
    if (guard < AGES_UIFLOW_MAX_DEPTH) {
        for (uint32_t i = 0; i < player.screens.size(); ++i) {
            const Screen* s = ctx.screen(player.screens[i]);
            if (!s || s->parent != id) continue;
            const uint32_t h = height_of(ctx, player, player.screens[i], guard + 1);
            if (h > below) below = h;
        }
    }
    return below + 1;
}

}  // namespace

void emit(Context& ctx, Player& player, const ages_uiflow_event& event)
{
    if (player.events.size() < AGES_UIFLOW_MAX_EVENTS && player.events.push(event)) return;
    if (!(player.flags & AGES_UIFLOW_PLAYER_EVENTS_LOST))
        ctx.host.logf(AGES_LOG_ERROR, "uiflow", "event queue full; events are being dropped (drain it more often)");
    player.flags |= AGES_UIFLOW_PLAYER_EVENTS_LOST;
}

void emit_screen(Context& ctx, Player& player, int32_t type, uint64_t screen)
{
    const Screen* s = screen ? ctx.screen(screen) : nullptr;
    ages_uiflow_event e{};
    e.type = type;
    e.screen.id = screen;
    if (s) {
        e.layer.id = s->layer;
        e.user = s->desc.user;
    }
    emit(ctx, player, e);
}

void activate(Context& ctx, Player& player, uint64_t screen)
{
    Screen* s = ctx.screen(screen);
    if (!s || s->active) return;
    s->active = 1;
    s->activation_seq = ctx.next_seq();
    player.bar_dirty = 1;
    emit_screen(ctx, player, AGES_UIFLOW_EV_SCREEN_ACTIVATED, screen);
    if (depth_of(ctx, screen) >= AGES_UIFLOW_MAX_DEPTH) return;
    for (uint32_t i = 0; i < player.screens.size(); ++i) {
        const Screen* c = ctx.screen(player.screens[i]);
        if (c && c->parent == screen && (c->desc.flags & AGES_UIFLOW_SCREEN_AUTO_ACTIVATE))
            activate(ctx, player, player.screens[i]);
    }
}

void deactivate_quiet(Context& ctx, Player& player, uint64_t screen)
{
    Screen* s = ctx.screen(screen);
    if (!s || !s->active) return;
    s->active = 0;
    player.bar_dirty = 1;
    holds_cancel_for_screen(ctx, player, screen);
    emit_screen(ctx, player, AGES_UIFLOW_EV_SCREEN_DEACTIVATED, screen);
}

void deactivate(Context& ctx, Player& player, uint64_t screen)
{
    const Screen* s = ctx.screen(screen);
    if (!s || !s->active) return;
    deactivate_quiet(ctx, player, screen);
    container_screen_deactivated(ctx, player, screen);
}

ages_result attach(Context& ctx, Player& player, uint64_t parent, uint64_t child)
{
    Screen* p = ctx.screen(parent);
    Screen* c = ctx.screen(child);
    if (!p || !c) return AGES_ERR_INVALID_HANDLE;
    if (p->player != player.id || c->player != player.id) return AGES_ERR_INVALID_ARG;
    if (c->layer || c->parent) return AGES_UIFLOW_ERR_IN_LAYER;
    uint64_t up = parent;
    for (uint32_t i = 0; up && i <= AGES_UIFLOW_MAX_DEPTH; ++i) {
        if (up == child) return AGES_UIFLOW_ERR_CYCLE;
        up = ctx.screen(up)->parent;
    }
    if (depth_of(ctx, parent) + height_of(ctx, player, child, 0) > AGES_UIFLOW_MAX_DEPTH) return AGES_ERR_STATE;
    c->parent = parent;
    c->attach_seq = ctx.next_seq();
    player.bar_dirty = 1;
    if (p->active && (c->desc.flags & AGES_UIFLOW_SCREEN_AUTO_ACTIVATE)) activate(ctx, player, child);
    return AGES_OK;
}

ages_result detach(Context& ctx, Player& player, uint64_t child)
{
    Screen* c = ctx.screen(child);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    if (!c->parent) return AGES_ERR_STATE;
    deactivate_quiet(ctx, player, child);
    c->parent = 0;
    player.bar_dirty = 1;
    return AGES_OK;
}

void destroy_screen(Context& ctx, Player& player, uint64_t screen)
{
    Screen* s = ctx.screen(screen);
    if (!s) return;
    deactivate(ctx, player, screen);
    if (s->layer) {
        Layer* l = ctx.layer(s->layer);
        if (l) layer_forget(ctx, player, *l, screen);
    }
    for (uint32_t i = 0; i < player.screens.size(); ++i) {
        const Screen* c = ctx.screen(player.screens[i]);
        if (c && c->parent == screen) detach(ctx, player, player.screens[i]);
    }
    s->parent = 0;
    bindings_remove_for_screen(ctx, player, screen);
    for (uint32_t i = 0; i < player.screens.size(); ++i) {
        if (player.screens[i] == screen) {
            player.screens.remove_at(i);
            break;
        }
    }
    ctx.screen_ids.free(screen);
    player.bar_dirty = 1;
}

bool receiving_order(Context& ctx, const Player& player, Array<uint64_t>& out)
{
    out.clear();
    if (!is_active(ctx, player.active_root)) return true;
    return visit(ctx, player, player.active_root, 1, out);
}

int32_t active_input_mode(const Player& player)
{
    return player.config.mode;
}

ages_result screen_back(Context& ctx, uint64_t screen)
{
    const Screen* s = ctx.screen(screen);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (!(s->desc.flags & AGES_UIFLOW_SCREEN_BACK_HANDLER)) return AGES_ERR_STATE;
    Player* player = ctx.player(s->player);
    if (!player) return AGES_ERR_INTERNAL;
    if (s->desc.flags & AGES_UIFLOW_SCREEN_HOST_HANDLES_BACK)
        emit_screen(ctx, *player, AGES_UIFLOW_EV_BACK_REQUESTED, screen);
    else
        deactivate(ctx, *player, screen);
    return AGES_OK;
}

void refresh(Context& ctx, Player& player)
{
    // The active root: the front-most layer that shows an active screen. A modal
    // screen that is shown or on its way in blocks everything behind it.
    uint64_t root = 0;
    for (uint32_t i = player.layers.size(); i-- > 0;) {
        const Layer* l = ctx.layer(player.layers[i]);
        if (!l) continue;
        if (is_active(ctx, l->shown)) {
            root = l->shown;
            break;
        }
        if (has_flag(ctx, l->shown, AGES_UIFLOW_SCREEN_MODAL) || has_flag(ctx, l->incoming, AGES_UIFLOW_SCREEN_MODAL))
            break;
    }

    // The leaf: follow the front-most active child that can take focus.
    uint64_t leaf = 0;
    if (root && !has_flag(ctx, root, AGES_UIFLOW_SCREEN_NO_ACTIVATION_FOCUS)) {
        leaf = root;
        for (uint32_t depth = 1; depth < AGES_UIFLOW_MAX_DEPTH; ++depth) {
            const uint64_t child = next_child(ctx, player, leaf, 0, AGES_UIFLOW_SCREEN_NO_ACTIVATION_FOCUS);
            if (!child) break;
            leaf = child;
        }
    }

    if (root != player.active_root) {
        player.active_root = root;
        player.bar_dirty = 1;
    }
    if (leaf != player.leaf) {
        player.leaf = leaf;
        player.bar_dirty = 1;
        ages_uiflow_event e{};
        e.type = AGES_UIFLOW_EV_LEAF_CHANGED;
        e.screen.id = leaf;
        const Screen* s = leaf ? ctx.screen(leaf) : nullptr;
        if (s) {
            e.layer.id = s->layer;
            e.user = s->focus_token;
        }
        emit(ctx, player, e);
    }

    // Between two screens (nothing active while a layer transitions) the applied
    // config stays, so a menu or modal on its way in never lets input through.
    if (!root) {
        for (uint32_t i = 0; i < player.layers.size(); ++i) {
            const Layer* l = ctx.layer(player.layers[i]);
            if (l && l->transition_left > 0.0f) return;
        }
    }

    // The input config: the nearest screen that has one, else the default.
    ages_uiflow_input_config config = player.desc.default_config;
    uint64_t node = leaf ? leaf : root;
    for (uint32_t depth = 0; node && depth < AGES_UIFLOW_MAX_DEPTH; ++depth) {
        const Screen* s = ctx.screen(node);
        if (!s) break;
        if (s->desc.flags & AGES_UIFLOW_SCREEN_HAS_INPUT_CONFIG) {
            config = s->desc.config;
            break;
        }
        node = s->parent;
    }
    if (memcmp(&config, &player.config, sizeof(config)) != 0) {
        player.config = config;
        ages_uiflow_event e{};
        e.type = AGES_UIFLOW_EV_INPUT_CONFIG_CHANGED;
        e.arg = uint32_t(config.mode);
        emit(ctx, player, e);
    }
}

}  // namespace uiflow
}  // namespace ages
