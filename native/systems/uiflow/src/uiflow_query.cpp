// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The READ entries of ages_uiflow_api, and events_drain.
#include "uiflow_internal.hpp"

namespace ages {
namespace uiflow {
namespace {

template <class T>
bool wants(const T* out, uint32_t version)
{
    return out && out->size >= sizeof(T) && out->version >= version;
}

}  // namespace

ages_result AGES_CALL events_drain(ages_plugin_ctx* ctx, ages_uiflow_player player, ages_uiflow_event* out_events,
                                   uint32_t capacity, uint32_t* out_count, uint32_t* out_remaining)
{
    if (!ctx || !out_count || !out_remaining || (capacity && !out_events)) return AGES_ERR_INVALID_ARG;
    Player* p = ctx->c.player(player.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    const uint32_t total = p->events.size();
    const uint32_t n = total < capacity ? total : capacity;
    for (uint32_t i = 0; i < n; ++i) out_events[i] = p->events[i];
    for (uint32_t i = n; i < total; ++i) p->events[i - n] = p->events[i];
    p->events.resize(total - n);  // shrinking never allocates
    if (total == n) p->flags &= ~AGES_UIFLOW_PLAYER_EVENTS_LOST;
    *out_count = n;
    *out_remaining = total - n;
    return AGES_OK;
}

ages_result AGES_CALL player_info(ages_plugin_ctx* ctx, ages_uiflow_player player, ages_uiflow_player_info* out)
{
    if (!ctx || !wants(out, AGES_UIFLOW_PLAYER_INFO_VERSION)) return AGES_ERR_INVALID_ARG;
    const Player* p = ctx->c.player(player.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    out->user = p->desc.user;
    out->active_root.id = p->active_root;
    out->leaf.id = p->leaf;
    out->config = p->config;
    out->input_type = p->input.current_type;
    out->family_id = p->input.family_id;
    out->flags = p->flags;
    out->pending_events = p->events.size();
    return AGES_OK;
}

ages_result AGES_CALL layer_info(ages_plugin_ctx* ctx, ages_uiflow_layer layer, ages_uiflow_layer_info* out)
{
    if (!ctx || !wants(out, AGES_UIFLOW_LAYER_INFO_VERSION)) return AGES_ERR_INVALID_ARG;
    const Layer* l = ctx->c.layer(layer.id);
    if (!l) return AGES_ERR_INVALID_HANDLE;
    out->user = l->desc.user;
    out->shown.id = l->shown;
    out->id = l->desc.id;
    out->z = l->desc.z;
    out->kind = l->desc.kind;
    out->transition_duration = l->desc.transition_duration;
    out->screen_count = l->screens.size();
    out->input_guard = l->transition_left > 0.0f ? 1u : 0u;
    return AGES_OK;
}

ages_result AGES_CALL screen_info(ages_plugin_ctx* ctx, ages_uiflow_screen screen, ages_uiflow_screen_info* out)
{
    if (!ctx || !wants(out, AGES_UIFLOW_SCREEN_INFO_VERSION)) return AGES_ERR_INVALID_ARG;
    Context& c = ctx->c;
    const Screen* s = c.screen(screen.id);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    const Player* p = c.player(s->player);
    if (!p) return AGES_ERR_INTERNAL;

    // Receiving input: active all the way up to the active root.
    bool receiving = false;
    uint64_t node = screen.id;
    for (uint32_t depth = 0; node && depth < AGES_UIFLOW_MAX_DEPTH; ++depth) {
        const Screen* n = c.screen(node);
        if (!n || !n->active) break;
        if (node == p->active_root) {
            receiving = true;
            break;
        }
        node = n->parent;
    }
    uint32_t children = 0;
    for (uint32_t i = 0; i < p->screens.size(); ++i) {
        const Screen* n = c.screen(p->screens[i]);
        if (n && n->parent == screen.id) ++children;
    }

    out->user = s->desc.user;
    out->player.id = s->player;
    out->layer.id = s->layer;
    out->parent.id = s->parent;
    out->flags = s->desc.flags;
    out->priority = s->desc.priority;
    out->active = s->active;
    out->receiving = receiving ? 1u : 0u;
    out->child_count = children;
    out->_pad0 = 0;
    return AGES_OK;
}

ages_result AGES_CALL layer_screens(ages_plugin_ctx* ctx, ages_uiflow_layer layer, ages_uiflow_screen* out,
                                    uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const Layer* l = ctx->c.layer(layer.id);
    if (!l) return AGES_ERR_INVALID_HANDLE;
    const uint32_t total = l->screens.size();
    for (uint32_t i = 0; i < total && i < capacity; ++i) out[i].id = l->screens[i];
    *out_count = total;
    return capacity < total ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result AGES_CALL screen_children(ages_plugin_ctx* ctx, ages_uiflow_screen screen, ages_uiflow_screen* out,
                                      uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    Context& c = ctx->c;
    const Screen* s = c.screen(screen.id);
    if (!s) return AGES_ERR_INVALID_HANDLE;
    const Player* p = c.player(s->player);
    if (!p) return AGES_ERR_INTERNAL;
    // Attach order: repeatedly take the smallest attach_seq after the last one.
    uint32_t total = 0;
    uint64_t last_seq = 0;
    for (;;) {
        uint64_t best = 0, best_seq = 0;
        for (uint32_t i = 0; i < p->screens.size(); ++i) {
            const Screen* n = c.screen(p->screens[i]);
            if (!n || n->parent != screen.id || n->attach_seq <= last_seq) continue;
            if (!best || n->attach_seq < best_seq) {
                best = p->screens[i];
                best_seq = n->attach_seq;
            }
        }
        if (!best) break;
        if (total < capacity) out[total].id = best;
        ++total;
        last_seq = best_seq;
    }
    *out_count = total;
    return capacity < total ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

}  // namespace uiflow
}  // namespace ages
