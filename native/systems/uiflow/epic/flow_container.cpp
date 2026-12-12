// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/CommonUI/Source/CommonUI/Private/Widgets/CommonActivatableWidgetContainer.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Layers: stacks and queues of screens, and the transition between the screen a
// layer shows and the one it should show.
#include "flow_internal.hpp"

namespace ages {
namespace uiflow {
namespace {

constexpr uint32_t kNotFound = 0xFFFFFFFFu;

uint32_t find(const Array<uint64_t>& list, uint64_t id)
{
    for (uint32_t i = 0; i < list.size(); ++i)
        if (list[i] == id) return i;
    return kNotFound;
}

void remove_id(Array<uint64_t>& list, uint64_t id)
{
    const uint32_t at = find(list, id);
    if (at != kNotFound) list.remove_at(at);
}

// What the layer should be showing: the top of a stack, the head of a queue.
uint64_t target_of(const Layer& layer)
{
    if (layer.screens.empty()) return 0;
    return layer.desc.kind == AGES_UIFLOW_LAYER_STACK ? layer.screens[layer.screens.size() - 1] : layer.screens[0];
}

void emit_transition(Context& ctx, Player& player, const Layer& layer, int32_t type, uint64_t incoming, float duration)
{
    const Screen* s = incoming ? ctx.screen(incoming) : nullptr;
    ages_uiflow_event e{};
    e.type = type;
    e.layer.id = layer.id;
    e.screen.id = incoming;
    e.user = s ? s->desc.user : 0;
    e.value = duration;
    emit(ctx, player, e);
}

// The screen has left the layer for good.
void release_now(Context& ctx, Player& player, Layer& layer, uint64_t screen)
{
    if (layer.shown == screen) layer.shown = 0;
    emit_screen(ctx, player, AGES_UIFLOW_EV_SCREEN_RELEASED, screen);
    Screen* s = ctx.screen(screen);
    if (s && s->layer == layer.id) s->layer = 0;
}

// Take a screen out of the list. The one being shown stays visible until the
// transition away from it ends, so its release waits for that.
void drop(Context& ctx, Player& player, Layer& layer, uint64_t screen)
{
    remove_id(layer.screens, screen);
    if (layer.root_screen == screen) layer.root_screen = 0;
    player.bar_dirty = 1;
    if (layer.shown == screen && layer.desc.transition_duration > 0.0f && layer.releasing.push(screen)) return;
    release_now(ctx, player, layer, screen);
}

// Move the layer towards its target.
void update(Context& ctx, Player& player, Layer& layer)
{
    const uint64_t target = target_of(layer);
    if (layer.transition_left > 0.0f) {
        layer.incoming = target;
        return;
    }
    if (target == layer.shown) return;
    if (layer.shown) deactivate_quiet(ctx, player, layer.shown);
    if (layer.desc.transition_duration > 0.0f) {
        layer.incoming = target;
        layer.transition_left = layer.desc.transition_duration;
        emit_transition(ctx, player, layer, AGES_UIFLOW_EV_TRANSITION_BEGIN, target, layer.desc.transition_duration);
        return;
    }
    layer.shown = target;
    if (target) activate(ctx, player, target);
}

void release_pending(Context& ctx, Player& player, Layer& layer)
{
    for (uint32_t i = 0; i < layer.releasing.size(); ++i)
        release_now(ctx, player, layer, layer.releasing[i]);
    layer.releasing.clear();
}

void finish_transition(Context& ctx, Player& player, Layer& layer)
{
    const uint64_t target = target_of(layer);
    layer.transition_left = 0.0f;
    layer.incoming = 0;
    emit_transition(ctx, player, layer, AGES_UIFLOW_EV_TRANSITION_END, target, 0.0f);
    release_pending(ctx, player, layer);
    layer.shown = target;
    player.bar_dirty = 1;
    if (target) activate(ctx, player, target);
}

}  // namespace

void container_screen_deactivated(Context& ctx, Player& player, uint64_t screen)
{
    const Screen* s = ctx.screen(screen);
    if (!s || !s->layer) return;
    Layer* layer = ctx.layer(s->layer);
    if (!layer || layer->shown != screen || find(layer->screens, screen) == kNotFound) return;
    if (screen == layer->root_screen) return;  // the root stays, inactive
    drop(ctx, player, *layer, screen);
    update(ctx, player, *layer);
}

ages_result layer_push(Context& ctx, Player& player, Layer& layer, uint64_t screen)
{
    Screen* s = ctx.screen(screen);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (s->player != player.id || layer.player != player.id) return AGES_ERR_INVALID_ARG;
    const bool returning = s->layer == layer.id && find(layer.releasing, screen) != kNotFound;
    if (s->parent || (s->layer && !returning)) return AGES_UIFLOW_ERR_IN_LAYER;
    if (!layer.screens.reserve(layer.screens.size() + 1)) return AGES_ERR_OUT_OF_MEMORY;
    if (returning) remove_id(layer.releasing, screen);
    deactivate_quiet(ctx, player, screen);
    layer.screens.push(screen);
    s->layer = layer.id;
    s->attach_seq = ctx.next_seq();
    player.bar_dirty = 1;
    update(ctx, player, layer);
    return AGES_OK;
}

ages_result layer_remove(Context& ctx, Player& player, Layer& layer, uint64_t screen)
{
    if (find(layer.screens, screen) == kNotFound) return AGES_ERR_NOT_FOUND;
    if (screen == layer.root_screen) return AGES_ERR_STATE;
    const Screen* s = ctx.screen(screen);
    if (s && s->active && layer.shown == screen) {
        deactivate(ctx, player, screen);  // pops it
        return AGES_OK;
    }
    drop(ctx, player, layer, screen);
    update(ctx, player, layer);
    return AGES_OK;
}

ages_result layer_set_root(Context& ctx, Player& player, Layer& layer, uint64_t screen)
{
    Screen* s = ctx.screen(screen);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    if (s->player != player.id || layer.player != player.id) return AGES_ERR_INVALID_ARG;
    if (layer.desc.kind != AGES_UIFLOW_LAYER_STACK) return AGES_ERR_UNSUPPORTED;
    if (!layer.screens.empty()) return AGES_ERR_STATE;
    if (s->parent || s->layer) return AGES_UIFLOW_ERR_IN_LAYER;
    if (!layer.screens.push(screen)) return AGES_ERR_OUT_OF_MEMORY;
    deactivate_quiet(ctx, player, screen);
    layer.root_screen = screen;
    s->layer = layer.id;
    s->attach_seq = ctx.next_seq();
    player.bar_dirty = 1;
    if (layer.transition_left > 0.0f) {
        layer.incoming = screen;
    } else {
        layer.shown = screen;  // the root appears without a transition
        activate(ctx, player, screen);
    }
    return AGES_OK;
}

void layer_release_all(Context& ctx, Player& player, Layer& layer, bool keep_root)
{
    const bool transitioning = layer.transition_left > 0.0f;
    const uint64_t root = keep_root ? layer.root_screen : 0;
    const bool root_was_shown = root && layer.shown == root && !transitioning;
    // Top first. The list shrinks as we go.
    for (uint32_t i = layer.screens.size(); i-- > 0;) {
        const uint64_t id = layer.screens[i];
        if (id == root) continue;
        deactivate_quiet(ctx, player, id);
        layer.screens.remove_at(i);
        release_now(ctx, player, layer, id);
    }
    if (!root) layer.root_screen = 0;
    release_pending(ctx, player, layer);
    layer.transition_left = 0.0f;
    layer.incoming = 0;
    layer.shown = root;
    player.bar_dirty = 1;
    if (transitioning) emit_transition(ctx, player, layer, AGES_UIFLOW_EV_TRANSITION_END, root, 0.0f);
    if (root && !root_was_shown) activate(ctx, player, root);
}

void layer_forget(Context& ctx, Player& player, Layer& layer, uint64_t screen)
{
    remove_id(layer.screens, screen);
    remove_id(layer.releasing, screen);
    if (layer.root_screen == screen) layer.root_screen = 0;
    if (layer.shown == screen) layer.shown = 0;
    if (layer.incoming == screen) layer.incoming = 0;
    Screen* s = ctx.screen(screen);
    if (s) s->layer = 0;
    player.bar_dirty = 1;
    update(ctx, player, layer);
}

void layer_tick(Context& ctx, Player& player, Layer& layer, float dt)
{
    if (!(layer.transition_left > 0.0f)) return;
    layer.transition_left -= dt;
    if (!(layer.transition_left > 0.0f)) finish_transition(ctx, player, layer);
}

}  // namespace uiflow
}  // namespace ages
