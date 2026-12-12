// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The uiflow plugin: descriptor, function table, argument checks and object
// lifetimes. Behaviour lives behind ages_uiflow_epic.h. Every MAIN entry that
// changes a player ends with finish(), which queues what changed.
#include <string.h>

#include "uiflow_internal.hpp"

namespace {

using ages::HandlePool;
using ages::Host;
using namespace ages::uiflow;

void finish(Context& c, Player& player)
{
    refresh(c, player);
    action_bar_flush(c, player);
}

// Zero-filled growth of an array indexed by pool slot.
template <class T>
bool cover(ages::Array<T>& array, uint32_t index)
{
    return index < array.size() || array.resize(index + 1);
}

bool finite_non_negative(float v)
{
    return v >= 0.0f && v <= 3.402823466e38f;
}

bool valid_config(const ages_uiflow_input_config& c)
{
    return c.mode >= AGES_UIFLOW_MODE_MENU && c.mode <= AGES_UIFLOW_MODE_ALL &&
           c.mouse_capture >= AGES_UIFLOW_CAPTURE_NONE && c.mouse_capture <= AGES_UIFLOW_CAPTURE_DURING_RIGHT &&
           c.mouse_lock >= AGES_UIFLOW_LOCK_NONE && c.mouse_lock <= AGES_UIFLOW_LOCK_FULLSCREEN;
}

bool valid_type(int32_t type)
{
    return type >= 0 && type < AGES_UIFLOW_INPUT_COUNT;
}

void free_player(Context& c, uint64_t id)
{
    Player* p = c.player(id);
    if (!p) return;
    bindings_remove_all(c, *p);
    for (uint32_t i = 0; i < p->screens.size(); ++i) c.screen_ids.free(p->screens[i]);
    for (uint32_t i = 0; i < p->layers.size(); ++i) {
        c.host.destroy(c.layers[HandlePool::index(p->layers[i])]);
        c.layers[HandlePool::index(p->layers[i])] = nullptr;
        c.layer_ids.free(p->layers[i]);
    }
    c.host.destroy(p);
    c.players[HandlePool::index(id)] = nullptr;
    c.player_ids.free(id);
}

// ---- catalog and players ----------------------------------------------------

ages_result AGES_CALL api_catalog_register(ages_plugin_ctx* ctx, uint64_t catalog_id, ages_cview blob)
{
    if (!ctx || !catalog_id || !blob.data) return AGES_ERR_INVALID_ARG;
    const ages_result r = catalog_register(ctx->c, catalog_id, blob);
    if (r == AGES_OK) {
        for (uint32_t i = 0; i < ctx->c.players.size(); ++i)
            if (ctx->c.players[i]) finish(ctx->c, *ctx->c.players[i]);
    }
    return r;
}

ages_result AGES_CALL api_catalog_unregister(ages_plugin_ctx* ctx, uint64_t catalog_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    return catalog_unregister(ctx->c, catalog_id);
}

ages_result AGES_CALL api_player_create(ages_plugin_ctx* ctx, const ages_uiflow_player_desc* desc,
                                        ages_uiflow_player* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof(*desc) || desc->version < AGES_UIFLOW_PLAYER_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    const uint32_t all = (1u << AGES_UIFLOW_INPUT_COUNT) - 1u;
    if (!valid_config(desc->default_config) || !valid_type(desc->initial_input) ||
        (desc->supported_inputs & ~all) || !(desc->supported_inputs & (1u << desc->initial_input)))
        return AGES_ERR_INVALID_ARG;
    Context& c = ctx->c;
    if (c.player_ids.size() >= AGES_UIFLOW_MAX_PLAYERS) return AGES_ERR_STATE;
    const uint64_t id = c.player_ids.alloc();
    if (!id) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    Player* p = cover(c.players, index) ? c.host.create<Player>(c.host) : nullptr;
    if (!p) {
        c.player_ids.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    p->desc = *desc;
    p->desc.size = sizeof(*desc);
    p->desc.version = AGES_UIFLOW_PLAYER_DESC_VERSION;
    p->id = id;
    p->config = desc->default_config;
    c.players[index] = p;
    const ages_result r = input_player_init(c, *p);
    if (r != AGES_OK) {
        free_player(c, id);
        return r;
    }
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL api_player_destroy(ages_plugin_ctx* ctx, ages_uiflow_player player)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    if (!ctx->c.player(player.id)) return AGES_ERR_INVALID_HANDLE;
    free_player(ctx->c, player.id);
    return AGES_OK;
}

// ---- layers -----------------------------------------------------------------

ages_result AGES_CALL api_layer_create(ages_plugin_ctx* ctx, ages_uiflow_player player,
                                       const ages_uiflow_layer_desc* desc, ages_uiflow_layer* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof(*desc) || desc->version < AGES_UIFLOW_LAYER_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if ((desc->kind != AGES_UIFLOW_LAYER_STACK && desc->kind != AGES_UIFLOW_LAYER_QUEUE) ||
        !finite_non_negative(desc->transition_duration))
        return AGES_ERR_INVALID_ARG;
    Context& c = ctx->c;
    Player* p = c.player(player.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (p->layers.size() >= AGES_UIFLOW_MAX_LAYERS) return AGES_ERR_STATE;
    if (!p->layers.reserve(p->layers.size() + 1)) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t id = c.layer_ids.alloc();
    if (!id) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    Layer* l = cover(c.layers, index) ? c.host.create<Layer>(c.host) : nullptr;
    if (!l) {
        c.layer_ids.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    l->desc = *desc;
    l->desc.size = sizeof(*desc);
    l->desc.version = AGES_UIFLOW_LAYER_DESC_VERSION;
    l->id = id;
    l->player = player.id;
    l->create_seq = c.next_seq();
    c.layers[index] = l;
    // Back to front: behind the first layer with a higher z.
    uint32_t at = 0;
    while (at < p->layers.size() && c.layer(p->layers[at])->desc.z <= desc->z) ++at;
    p->layers.insert(at, id);
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL api_layer_destroy(ages_plugin_ctx* ctx, ages_uiflow_layer layer)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Context& c = ctx->c;
    Layer* l = c.layer(layer.id);
    if (!l) return AGES_ERR_INVALID_HANDLE;
    Player* p = c.player(l->player);
    if (!p) return AGES_ERR_INTERNAL;
    layer_release_all(c, *p, *l, false);
    for (uint32_t i = 0; i < p->layers.size(); ++i) {
        if (p->layers[i] == layer.id) {
            p->layers.remove_at(i);
            break;
        }
    }
    c.host.destroy(l);
    c.layers[HandlePool::index(layer.id)] = nullptr;
    c.layer_ids.free(layer.id);
    finish(c, *p);
    return AGES_OK;
}

ages_result AGES_CALL api_layer_clear(ages_plugin_ctx* ctx, ages_uiflow_layer layer)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Context& c = ctx->c;
    Layer* l = c.layer(layer.id);
    if (!l) return AGES_ERR_INVALID_HANDLE;
    Player* p = c.player(l->player);
    if (!p) return AGES_ERR_INTERNAL;
    layer_release_all(c, *p, *l, true);
    finish(c, *p);
    return AGES_OK;
}

// The three entries that take a layer and a screen.
ages_result with_layer(ages_plugin_ctx* ctx, ages_uiflow_layer layer, ages_uiflow_screen screen,
                       ages_result (*fn)(Context&, Player&, Layer&, uint64_t))
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Context& c = ctx->c;
    Layer* l = c.layer(layer.id);
    if (!l || !c.screen(screen.id)) return AGES_ERR_INVALID_HANDLE;
    Player* p = c.player(l->player);
    if (!p) return AGES_ERR_INTERNAL;
    const ages_result r = fn(c, *p, *l, screen.id);
    finish(c, *p);
    return r;
}

ages_result AGES_CALL api_layer_push(ages_plugin_ctx* ctx, ages_uiflow_layer layer, ages_uiflow_screen screen)
{
    return with_layer(ctx, layer, screen, layer_push);
}

ages_result AGES_CALL api_layer_remove(ages_plugin_ctx* ctx, ages_uiflow_layer layer, ages_uiflow_screen screen)
{
    return with_layer(ctx, layer, screen, layer_remove);
}

ages_result AGES_CALL api_layer_set_root(ages_plugin_ctx* ctx, ages_uiflow_layer layer, ages_uiflow_screen screen)
{
    return with_layer(ctx, layer, screen, layer_set_root);
}

// ---- screens ----------------------------------------------------------------

ages_result AGES_CALL api_screen_create(ages_plugin_ctx* ctx, ages_uiflow_player player,
                                        const ages_uiflow_screen_desc* desc, ages_uiflow_screen* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof(*desc) || desc->version < AGES_UIFLOW_SCREEN_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    const uint32_t known = 2u * AGES_UIFLOW_SCREEN_HAS_INPUT_CONFIG - 1u;
    if ((desc->flags & ~known) ||
        ((desc->flags & AGES_UIFLOW_SCREEN_HAS_INPUT_CONFIG) && !valid_config(desc->config)))
        return AGES_ERR_INVALID_ARG;
    Context& c = ctx->c;
    Player* p = c.player(player.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    if (c.screen_ids.size() >= AGES_UIFLOW_MAX_SCREENS) return AGES_ERR_STATE;
    if (!p->screens.reserve(p->screens.size() + 1)) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t id = c.screen_ids.alloc();
    if (!id) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t index = HandlePool::index(id);
    if (!cover(c.screens, index)) {
        c.screen_ids.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    Screen s{};
    s.desc = *desc;
    s.desc.size = sizeof(*desc);
    s.desc.version = AGES_UIFLOW_SCREEN_DESC_VERSION;
    s.player = player.id;
    c.screens[index] = s;
    p->screens.push(id);
    if ((desc->flags & AGES_UIFLOW_SCREEN_BACK_HANDLER) && p->desc.back_action_id) {
        const ages_result r = back_binding_add(c, *p, id);
        if (r != AGES_OK) {
            destroy_screen(c, *p, id);
            finish(c, *p);
            return r;
        }
    }
    out->id = id;
    finish(c, *p);
    return AGES_OK;
}

// Look up a screen and its player.
ages_result resolve(ages_plugin_ctx* ctx, ages_uiflow_screen screen, Screen** out_screen, Player** out_player)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    *out_screen = ctx->c.screen(screen.id);
    if (!*out_screen) return AGES_ERR_INVALID_HANDLE;
    *out_player = ctx->c.player((*out_screen)->player);
    return *out_player ? AGES_OK : AGES_ERR_INTERNAL;
}

ages_result AGES_CALL api_screen_destroy(ages_plugin_ctx* ctx, ages_uiflow_screen screen)
{
    Screen* s = nullptr;
    Player* p = nullptr;
    const ages_result r = resolve(ctx, screen, &s, &p);
    if (r != AGES_OK) return r;
    destroy_screen(ctx->c, *p, screen.id);
    finish(ctx->c, *p);
    return AGES_OK;
}

ages_result AGES_CALL api_screen_attach(ages_plugin_ctx* ctx, ages_uiflow_screen parent, ages_uiflow_screen child)
{
    Screen* s = nullptr;
    Player* p = nullptr;
    ages_result r = resolve(ctx, parent, &s, &p);
    if (r != AGES_OK) return r;
    r = attach(ctx->c, *p, parent.id, child.id);
    finish(ctx->c, *p);
    return r;
}

ages_result AGES_CALL api_screen_detach(ages_plugin_ctx* ctx, ages_uiflow_screen child)
{
    Screen* s = nullptr;
    Player* p = nullptr;
    ages_result r = resolve(ctx, child, &s, &p);
    if (r != AGES_OK) return r;
    r = detach(ctx->c, *p, child.id);
    finish(ctx->c, *p);
    return r;
}

ages_result AGES_CALL api_screen_activate(ages_plugin_ctx* ctx, ages_uiflow_screen screen)
{
    Screen* s = nullptr;
    Player* p = nullptr;
    const ages_result r = resolve(ctx, screen, &s, &p);
    if (r != AGES_OK) return r;
    if (s->active) return AGES_OK;
    if (s->layer) {
        const Layer* l = ctx->c.layer(s->layer);
        if (!l || l->shown != screen.id || l->transition_left > 0.0f) return AGES_ERR_STATE;
    }
    activate(ctx->c, *p, screen.id);
    finish(ctx->c, *p);
    return AGES_OK;
}

ages_result AGES_CALL api_screen_deactivate(ages_plugin_ctx* ctx, ages_uiflow_screen screen)
{
    Screen* s = nullptr;
    Player* p = nullptr;
    const ages_result r = resolve(ctx, screen, &s, &p);
    if (r != AGES_OK) return r;
    deactivate(ctx->c, *p, screen.id);
    finish(ctx->c, *p);
    return AGES_OK;
}

ages_result AGES_CALL api_screen_back(ages_plugin_ctx* ctx, ages_uiflow_screen screen)
{
    Screen* s = nullptr;
    Player* p = nullptr;
    ages_result r = resolve(ctx, screen, &s, &p);
    if (r != AGES_OK) return r;
    r = screen_back(ctx->c, screen.id);
    finish(ctx->c, *p);
    return r;
}

ages_result AGES_CALL api_screen_focus_set(ages_plugin_ctx* ctx, ages_uiflow_screen screen, uint64_t token)
{
    Screen* s = nullptr;
    Player* p = nullptr;
    const ages_result r = resolve(ctx, screen, &s, &p);
    if (r != AGES_OK) return r;
    s->focus_token = token;
    return AGES_OK;
}

// ---- bindings and input -----------------------------------------------------

ages_result AGES_CALL api_binding_add(ages_plugin_ctx* ctx, ages_uiflow_player player,
                                      const ages_uiflow_binding_desc* desc, ages_uiflow_binding* out)
{
    if (!ctx || !desc || !out || desc->size < sizeof(*desc) || desc->version < AGES_UIFLOW_BINDING_DESC_VERSION)
        return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    Player* p = ctx->c.player(player.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = binding_add(ctx->c, *p, *desc, &out->id);
    finish(ctx->c, *p);
    return r;
}

ages_result AGES_CALL api_binding_remove(ages_plugin_ctx* ctx, ages_uiflow_binding binding)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const Binding* b = ctx->c.binding(binding.id);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    Player* p = ctx->c.player(b->player);
    if (!p) return AGES_ERR_INTERNAL;
    const ages_result r = binding_remove(ctx->c, binding.id);
    finish(ctx->c, *p);
    return r;
}

ages_result AGES_CALL api_input_key(ages_plugin_ctx* ctx, ages_uiflow_player player,
                                    const ages_uiflow_key_event* event, int32_t* out_route)
{
    if (!ctx || !event || !out_route) return AGES_ERR_INVALID_ARG;
    *out_route = AGES_UIFLOW_ROUTE_UNHANDLED;
    if (!event->key_id || !valid_type(event->input_type) || event->event < AGES_UIFLOW_KEY_PRESSED ||
        event->event > AGES_UIFLOW_KEY_REPEAT)
        return AGES_ERR_INVALID_ARG;
    Player* p = ctx->c.player(player.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = input_key(ctx->c, *p, *event, out_route);
    finish(ctx->c, *p);
    return r;
}

ages_result AGES_CALL api_input_pointer(ages_plugin_ctx* ctx, ages_uiflow_player player, int32_t input_type,
                                        float magnitude, int32_t* out_blocked)
{
    if (!ctx || !out_blocked || !valid_type(input_type) || !finite_non_negative(magnitude))
        return AGES_ERR_INVALID_ARG;
    *out_blocked = 0;
    Player* p = ctx->c.player(player.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = input_pointer(ctx->c, *p, input_type, magnitude, out_blocked);
    finish(ctx->c, *p);
    return r;
}

ages_result AGES_CALL api_input_hardware(ages_plugin_ctx* ctx, ages_uiflow_player player, uint32_t hardware_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Player* p = ctx->c.player(player.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = input_hardware(ctx->c, *p, hardware_id);
    finish(ctx->c, *p);
    return r;
}

ages_result AGES_CALL api_input_filter_set(ages_plugin_ctx* ctx, ages_uiflow_player player, int32_t input_type,
                                           uint32_t reason_id, int32_t block)
{
    if (!ctx || !valid_type(input_type) || !reason_id) return AGES_ERR_INVALID_ARG;
    Player* p = ctx->c.player(player.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = input_filter_set(ctx->c, *p, input_type, reason_id, block != 0);
    finish(ctx->c, *p);
    return r;
}

ages_result AGES_CALL api_input_lock_set(ages_plugin_ctx* ctx, ages_uiflow_player player, uint32_t lock_id,
                                         int32_t input_type, int32_t locked)
{
    if (!ctx || !valid_type(input_type) || !lock_id) return AGES_ERR_INVALID_ARG;
    Player* p = ctx->c.player(player.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    const ages_result r = input_lock_set(ctx->c, *p, lock_id, input_type, locked != 0);
    finish(ctx->c, *p);
    return r;
}

ages_result AGES_CALL api_tick(ages_plugin_ctx* ctx, float dt)
{
    if (!ctx || !finite_non_negative(dt)) return AGES_ERR_INVALID_ARG;
    Context& c = ctx->c;
    c.now += double(dt);
    for (uint32_t i = 0; i < c.players.size(); ++i) {
        Player* p = c.players[i];
        if (!p) continue;
        for (uint32_t j = 0; j < p->layers.size(); ++j) layer_tick(c, *p, *c.layer(p->layers[j]), dt);
        input_tick(c, *p, dt);
        finish(c, *p);
    }
    return AGES_OK;
}

ages_result AGES_CALL api_action_bar(ages_plugin_ctx* ctx, ages_uiflow_player player, ages_uiflow_bar_entry* out,
                                     uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const Player* p = ctx->c.player(player.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    return action_bar(ctx->c, *p, out, capacity, out_count);
}

ages_result AGES_CALL api_glyph(ages_plugin_ctx* ctx, ages_uiflow_player player, uint32_t action_id,
                                uint32_t* out_key_id, uint32_t* out_glyph_id)
{
    if (!ctx || !action_id || !out_key_id || !out_glyph_id) return AGES_ERR_INVALID_ARG;
    *out_key_id = 0;
    *out_glyph_id = 0;
    const Player* p = ctx->c.player(player.id);
    if (!p) return AGES_ERR_INVALID_HANDLE;
    return glyph(ctx->c, *p, action_id, out_key_id, out_glyph_id);
}

const ages_uiflow_api kApi = {
    sizeof(ages_uiflow_api), AGES_UIFLOW_API_MINOR,
    api_catalog_register, api_catalog_unregister,
    api_player_create, api_player_destroy,
    api_layer_create, api_layer_destroy, api_layer_clear,
    api_screen_create, api_screen_destroy,
    api_layer_push, api_layer_remove, api_layer_set_root,
    api_screen_attach, api_screen_detach,
    api_screen_activate, api_screen_deactivate, api_screen_back, api_screen_focus_set,
    api_binding_add, api_binding_remove,
    api_input_key, api_input_pointer, api_input_hardware, api_input_filter_set, api_input_lock_set,
    api_tick,
    events_drain, player_info, layer_info, screen_info, layer_screens, screen_children,
    api_action_bar, api_glyph,
};

// ---- plugin -----------------------------------------------------------------

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    // 104: host API version 1; parallel_for flags are not used here.
    if (!host || !out || host->size < 104u) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    Context& c = ctx->c;
    for (uint32_t i = 0; i < c.players.size(); ++i)
        if (c.players[i]) free_player(c, c.players[i]->id);
    catalogs_destroy(c);
    const Host host = c.host;
    host.destroy(ctx);
}

ages_result AGES_CALL save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    return state_save(ctx->c, out);
}

ages_result AGES_CALL load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    return state_load(ctx->c, blob, blob_size);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    static const struct {
        const char* key;
        int64_t value;
    } kLimits[] = {
        { "max_players", AGES_UIFLOW_MAX_PLAYERS },
        { "max_layers", AGES_UIFLOW_MAX_LAYERS },
        { "max_screens", AGES_UIFLOW_MAX_SCREENS },
        { "max_depth", AGES_UIFLOW_MAX_DEPTH },
        { "max_bindings", AGES_UIFLOW_MAX_BINDINGS },
        { "max_events", AGES_UIFLOW_MAX_EVENTS },
        { "max_catalogs", AGES_UIFLOW_MAX_CATALOGS },
        { "max_actions", AGES_UIFLOW_MAX_ACTIONS },
    };
    for (const auto& limit : kLimits) {
        if (strcmp(limit.key, key) == 0) {
            *out = limit.value;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "uiflow", AGES_BUILD_ID, AGES_UIFLOW_API_MAJOR, AGES_UIFLOW_API_MINOR,
    AGES_UIFLOW_STATE_SCHEMA, AGES_UIFLOW_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_DETERMINISTIC,
    init, shutdown, save, load, query_key, &kApi,
};

}  // namespace

AGES_PLUGIN_ENTRY(uiflow) { return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr; }
