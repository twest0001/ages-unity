/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* A catalog and a scripted session of ages_uiflow, shared by the tests and the
 * ages_host_cli scenario. C11 and C++17; public API only. */
#ifndef AGES_UIFLOW_FIXTURE_H
#define AGES_UIFLOW_FIXTURE_H

#include <string.h>

#include "ages/ages_uiflow.h"

#define FIX_CATALOG_ID 1u
#define FIX_CATALOG_SIZE (32u + 2u * 24u + 4u * 24u + 2u * 16u + 8u)
#define FIX_DT (1.0f / 60.0f)

typedef struct fix_session {
    ages_uiflow_player player;
    ages_uiflow_layer game, menu, modal, toast;
    ages_uiflow_screen hud, pause, tab, confirm, note;
} fix_session;

typedef void (*fix_trace)(void* user, const void* data, uint64_t size);

static inline ages_uiflow_key_def fix_key(const char* key, int32_t type, float hold, float rollback)
{
    ages_uiflow_key_def k;
    memset(&k, 0, sizeof(k));
    k.key_id = ages_name_id(key);
    k.input_type = type;
    k.hold_time = hold;
    k.rollback_time = rollback;
    return k;
}

/* Back (escape, pad east) and Confirm (enter, pad south held 0.5 s). */
static inline void fix_catalog(uint8_t out[FIX_CATALOG_SIZE])
{
    ages_uiflow_catalog_header h;
    ages_uiflow_action_def a[2];
    ages_uiflow_key_def k[4];
    ages_uiflow_glyph_def g[2];
    ages_uiflow_family_rule rule;
    const uint32_t back = ages_name_id("Back"), confirm = ages_name_id("Confirm");
    const int back_first = back < confirm; /* actions are sorted by id */
    const int b = back_first ? 0 : 1, c = back_first ? 1 : 0;
    uint8_t* p = out;
    memset(&h, 0, sizeof(h));
    memset(a, 0, sizeof(a));
    memset(g, 0, sizeof(g));
    h.magic = AGES_UIFLOW_CATALOG_MAGIC;
    h.version = AGES_UIFLOW_CATALOG_VERSION;
    h.header_size = sizeof(h);
    h.total_size = FIX_CATALOG_SIZE;
    h.action_count = 2;
    h.key_count = 4;
    h.glyph_count = 2;
    h.rule_count = 1;
    a[b].action_id = back;
    a[b].flags = AGES_UIFLOW_ACTION_BACK;
    a[b].nav_priority = 10;
    a[c].action_id = confirm;
    a[0].key_count = 2;
    a[1].key_begin = 2;
    a[1].key_count = 2;
    k[2 * b] = fix_key("kb/escape", AGES_UIFLOW_INPUT_KBM, 0.0f, 0.0f);
    k[2 * b + 1] = fix_key("pad/east", AGES_UIFLOW_INPUT_GAMEPAD, 0.0f, 0.0f);
    k[2 * c] = fix_key("kb/enter", AGES_UIFLOW_INPUT_KBM, 0.0f, 0.0f);
    k[2 * c + 1] = fix_key("pad/south", AGES_UIFLOW_INPUT_GAMEPAD, 0.5f, 0.25f);
    g[0].key_id = ages_name_id("pad/south");
    g[0].glyph_id = ages_name_id("glyph/south");
    g[1].key_id = ages_name_id("pad/east");
    g[1].glyph_id = ages_name_id("glyph/east");
    rule.hardware_id = ages_name_id("DualSenseGamepadHID");
    rule.family_id = ages_name_id("ds");
    memcpy(p, &h, sizeof(h));
    p += sizeof(h);
    memcpy(p, a, sizeof(a));
    p += sizeof(a);
    memcpy(p, k, sizeof(k));
    p += sizeof(k);
    memcpy(p, g, sizeof(g));
    p += sizeof(g);
    memcpy(p, &rule, sizeof(rule));
}

static inline ages_result fix_register(const ages_uiflow_api* api, ages_plugin_ctx* ctx)
{
    uint8_t blob[FIX_CATALOG_SIZE];
    ages_cview view;
    fix_catalog(blob);
    memset(&view, 0, sizeof(view));
    view.data = blob;
    view.count = FIX_CATALOG_SIZE;
    view.stride = 1;
    return api->catalog_register(ctx, FIX_CATALOG_ID, view);
}

static inline ages_result fix_screen(const ages_uiflow_api* api, ages_plugin_ctx* ctx, const fix_session* s,
                                     uint64_t user, uint32_t flags, int32_t mode, ages_uiflow_screen* out)
{
    ages_uiflow_screen_desc d;
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.version = AGES_UIFLOW_SCREEN_DESC_VERSION;
    d.user = user;
    d.flags = flags | AGES_UIFLOW_SCREEN_HAS_INPUT_CONFIG;
    d.config.mode = mode;
    return api->screen_create(ctx, s->player, &d, out);
}

static inline ages_result fix_layer(const ages_uiflow_api* api, ages_plugin_ctx* ctx, const fix_session* s,
                                    int32_t z, int32_t kind, float duration, ages_uiflow_layer* out)
{
    ages_uiflow_layer_desc d;
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.version = AGES_UIFLOW_LAYER_DESC_VERSION;
    d.z = z;
    d.kind = kind;
    d.transition_duration = duration;
    return api->layer_create(ctx, s->player, &d, out);
}

static inline ages_result fix_setup(const ages_uiflow_api* api, ages_plugin_ctx* ctx, fix_session* s)
{
    ages_uiflow_player_desc d;
    ages_result r;
    memset(s, 0, sizeof(*s));
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.version = AGES_UIFLOW_PLAYER_DESC_VERSION;
    d.catalog_id = FIX_CATALOG_ID;
    d.default_config.mode = AGES_UIFLOW_MODE_GAME;
    d.back_action_id = ages_name_id("Back");
    d.supported_inputs = 7u;
    r = api->player_create(ctx, &d, &s->player);
    if (r >= 0) r = fix_layer(api, ctx, s, 0, AGES_UIFLOW_LAYER_STACK, 0.0f, &s->game);
    if (r >= 0) r = fix_layer(api, ctx, s, 10, AGES_UIFLOW_LAYER_STACK, 0.2f, &s->menu);
    if (r >= 0) r = fix_layer(api, ctx, s, 20, AGES_UIFLOW_LAYER_STACK, 0.15f, &s->modal);
    if (r >= 0) r = fix_layer(api, ctx, s, 30, AGES_UIFLOW_LAYER_QUEUE, 0.2f, &s->toast);
    if (r >= 0) r = fix_screen(api, ctx, s, 1, 0, AGES_UIFLOW_MODE_GAME, &s->hud);
    if (r >= 0) r = api->layer_set_root(ctx, s->game, s->hud);
    return r;
}

static inline void fix_press(const ages_uiflow_api* api, ages_plugin_ctx* ctx, const fix_session* s,
                             const char* key, int32_t type, int32_t event, void* user, fix_trace trace)
{
    ages_uiflow_key_event e;
    int32_t route = -1;
    ages_result r;
    memset(&e, 0, sizeof(e));
    e.key_id = ages_name_id(key);
    e.input_type = type;
    e.event = event;
    r = api->input_key(ctx, s->player, &e, &route);
    trace(user, &r, sizeof(r));
    trace(user, &route, sizeof(route));
}

/* Drain and trace every event and the action bar; destroy released screens. */
static inline void fix_drain(const ages_uiflow_api* api, ages_plugin_ctx* ctx, const fix_session* s,
                             void* user, fix_trace trace)
{
    ages_uiflow_event events[8];
    ages_uiflow_bar_entry bar[8];
    uint32_t n = 0, left = 0, i;
    do {
        if (api->events_drain(ctx, s->player, events, 8, &n, &left) < 0) return;
        for (i = 0; i < n; ++i) {
            trace(user, &events[i], sizeof(events[i]));
            if (events[i].type == AGES_UIFLOW_EV_SCREEN_RELEASED) api->screen_destroy(ctx, events[i].screen);
        }
    } while (left);
    n = 0;
    if (api->action_bar(ctx, s->player, bar, 8, &n) >= 0) trace(user, bar, (uint64_t)n * sizeof(bar[0]));
}

/* One frame of the script, which repeats every 150 frames. */
static inline ages_result fix_frame(const ages_uiflow_api* api, ages_plugin_ctx* ctx, fix_session* s,
                                    uint32_t frame, void* user, fix_trace trace)
{
    const uint32_t f = frame % 150u;
    ages_uiflow_binding_desc b;
    ages_uiflow_binding binding;
    ages_result r = AGES_OK;
    memset(&b, 0, sizeof(b));
    b.size = sizeof(b);
    b.version = AGES_UIFLOW_BINDING_DESC_VERSION;
    b.action_id = ages_name_id("Confirm");
    b.flags = AGES_UIFLOW_BIND_CONSUME | AGES_UIFLOW_BIND_SHOW_IN_BAR;
    b.input_mode = AGES_UIFLOW_MODE_MENU;
    if (f == 5) {
        r = fix_screen(api, ctx, s, 2, AGES_UIFLOW_SCREEN_BACK_HANDLER | AGES_UIFLOW_SCREEN_BACK_IN_ACTION_BAR,
                       AGES_UIFLOW_MODE_MENU, &s->pause);
        if (r >= 0) r = api->layer_push(ctx, s->menu, s->pause);
        b.screen = s->pause;
        b.user = 77;
        if (r >= 0) r = api->binding_add(ctx, s->player, &b, &binding);
    } else if (f == 20) {
        r = fix_screen(api, ctx, s, 3, AGES_UIFLOW_SCREEN_AUTO_ACTIVATE, AGES_UIFLOW_MODE_MENU, &s->tab);
        if (r >= 0) r = api->screen_attach(ctx, s->pause, s->tab);
    } else if (f == 25) {
        r = api->input_hardware(ctx, s->player, ages_name_id("DualSenseGamepadHID"));
    } else if (f == 30 || f == 43) {
        fix_press(api, ctx, s, "pad/south", AGES_UIFLOW_INPUT_GAMEPAD, AGES_UIFLOW_KEY_PRESSED, user, trace);
    } else if (f == 40 || f == 85) {
        fix_press(api, ctx, s, "pad/south", AGES_UIFLOW_INPUT_GAMEPAD, AGES_UIFLOW_KEY_RELEASED, user, trace);
    } else if (f == 90) {
        r = fix_screen(api, ctx, s, 4, AGES_UIFLOW_SCREEN_BACK_HANDLER | AGES_UIFLOW_SCREEN_MODAL,
                       AGES_UIFLOW_MODE_MENU, &s->confirm);
        if (r >= 0) r = api->layer_push(ctx, s->modal, s->confirm);
    } else if (f == 110 || f == 130) {
        fix_press(api, ctx, s, "kb/escape", AGES_UIFLOW_INPUT_KBM, AGES_UIFLOW_KEY_PRESSED, user, trace);
        fix_press(api, ctx, s, "kb/escape", AGES_UIFLOW_INPUT_KBM, AGES_UIFLOW_KEY_RELEASED, user, trace);
    } else if (f == 132) {
        /* After the last back: a shown toast is in front and takes input. */
        r = fix_screen(api, ctx, s, 5, 0, AGES_UIFLOW_MODE_ALL, &s->note);
        if (r >= 0) r = api->layer_push(ctx, s->toast, s->note);
    } else if (f == 148) {
        r = api->screen_deactivate(ctx, s->note);
        if (r >= 0) r = api->screen_destroy(ctx, s->tab);
    }
    if (r < 0) return r;
    r = api->tick(ctx, FIX_DT);
    if (r < 0) return r;
    fix_drain(api, ctx, s, user, trace);
    return AGES_OK;
}

#endif
