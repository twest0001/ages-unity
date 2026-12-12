/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* 256 conversations over one graph with a linked sub-conversation, a repeat
 * choice, a host action, native and host effects, and the returns. The host
 * answers by a seeded rule; every command and choice list goes into the trace,
 * so a run with hot swaps must match an uninterrupted one. */
#include <string.h>

#include "ages/ages_dialog.h"
#include "scenarios.h"

#define TALKERS 256
#define ASSET_ID 0x4449414C4F473031ull
#define ENTRY_TALK 1u
#define ENTRY_SUB 2u

#define TRY(call)                    \
    do {                             \
        const ages_result r_ = call; \
        if (r_ < 0) return r_;       \
    } while (0)

typedef struct talker {
    ages_dialog_instance inst;
    uint32_t lcg;
} talker;

typedef struct dialog_host {
    talker talkers[TALKERS];
    ages_dialog_cmd cmds[AGES_DIALOG_MAX_CMDS];
} dialog_host;

enum { V_GOLD, V_ITEMS, VAR_COUNT };
enum { C_ITEM, C_PAY, C_LEAVE, C_ASK, CHOICE_COUNT };
enum { NODES = 10, LINKS = 14, EFFECTS = 4 };

typedef struct dialog_blob {
    ages_dialog_asset_header header;
    ages_dialog_node_def nodes[NODES];
    uint32_t links[LINKS];
    ages_dialog_requirement_def requirements[1];
    ages_dialog_effect_def effects[EFFECTS];
    ages_dialog_choice_def choices[CHOICE_COUNT];
    ages_dialog_var_def vars[VAR_COUNT];
    ages_dialog_entry_def entries[2];
} dialog_blob;

/* Node ids are index + 1. `links` below holds indices. */
static void node(dialog_blob* b, uint32_t i, int32_t kind, uint32_t link_begin, uint32_t link_count)
{
    ages_dialog_node_def* n = &b->nodes[i];
    n->id = i + 1;
    n->kind = kind;
    n->branch_order = AGES_DIALOG_ORDER_RANDOM;
    n->link_begin = link_begin;
    n->link_count = link_count;
    n->speaker_id = 7;
    n->text_id = 100 + i;
}

static void build(dialog_blob* b)
{
    static const uint32_t links[LINKS] = {
        1, 2, 3, 7, /* node 0: the hub */
        5,          /* node 1: back to the last choice */
        0,          /* node 2: after the sub-conversation, the hub again */
        4,          /* node 3: after paying */
        0, 6,       /* node 4: the hub or start over */
        9,          /* node 8: the sub-conversation's answer */
        0,          /* entry TALK */
        8,          /* entry SUB */
        0, 0,       /* spare */
    };
    memset(b, 0, sizeof(*b));
    b->header.magic = AGES_DIALOG_ASSET_MAGIC;
    b->header.version = AGES_DIALOG_ASSET_VERSION;
    b->header.header_size = sizeof(b->header);
    b->header.total_size = sizeof(*b);
    b->header.node_count = NODES;
    b->header.link_count = LINKS;
    b->header.requirement_count = 1;
    b->header.effect_count = EFFECTS;
    b->header.choice_count = CHOICE_COUNT;
    b->header.var_count = VAR_COUNT;
    b->header.entry_count = 2;
    memcpy(b->links, links, sizeof(links));

    node(b, 0, AGES_DIALOG_NODE_LINE, 0, 4);
    node(b, 1, AGES_DIALOG_NODE_LINE, 4, 1);
    b->nodes[1].choice_begin = C_ITEM;
    b->nodes[1].choice_count = 1;
    node(b, 2, AGES_DIALOG_NODE_LINK, 5, 1);
    b->nodes[2].link_entry_id = ENTRY_SUB;
    node(b, 3, AGES_DIALOG_NODE_ACTION, 6, 1);
    b->nodes[3].task_kind = 42;
    b->nodes[3].choice_begin = C_PAY;
    b->nodes[3].choice_count = 1;
    b->nodes[3].requirement_count = 1;
    b->nodes[3].effect_begin = 0;
    b->nodes[3].effect_count = 2;
    node(b, 4, AGES_DIALOG_NODE_PASS, 7, 2);
    b->nodes[4].effect_begin = 2;
    b->nodes[4].effect_count = 1;
    node(b, 5, AGES_DIALOG_NODE_RETURN_LAST, 0, 0);
    node(b, 6, AGES_DIALOG_NODE_RETURN_START, 0, 0);
    node(b, 7, AGES_DIALOG_NODE_LINE, 0, 0);
    b->nodes[7].choice_begin = C_LEAVE;
    b->nodes[7].choice_count = 1;
    node(b, 8, AGES_DIALOG_NODE_LINE, 9, 1);
    b->nodes[8].choice_begin = C_ASK;
    b->nodes[8].choice_count = 1;
    node(b, 9, AGES_DIALOG_NODE_PASS, 0, 0);
    b->nodes[9].effect_begin = 3;
    b->nodes[9].effect_count = 1;

    b->requirements[0].var = V_GOLD;
    b->requirements[0].op = AGES_DIALOG_OP_GE;
    b->requirements[0].constant_bits = 3;
    b->requirements[0].on_fail = AGES_DIALOG_REQ_FAILED_VISIBLE;

    b->effects[0].kind = AGES_DIALOG_EFFECT_ADD;
    b->effects[0].target = V_GOLD;
    b->effects[0].bits = (uint32_t)-3;
    b->effects[1].kind = AGES_DIALOG_EFFECT_HOST;
    b->effects[1].target = 5;
    b->effects[1].bits = 9;
    b->effects[2].kind = AGES_DIALOG_EFFECT_ADD;
    b->effects[2].target = V_GOLD;
    b->effects[2].bits = 1;
    b->effects[3].kind = AGES_DIALOG_EFFECT_ADD;
    b->effects[3].target = V_ITEMS;
    b->effects[3].bits = 1;

    for (uint32_t i = 0; i < CHOICE_COUNT; ++i) {
        b->choices[i].text_id = 200 + i;
        b->choices[i].repeat_var = AGES_DIALOG_NONE;
    }
    b->choices[C_ITEM].repeat_var = V_ITEMS;

    b->vars[V_GOLD].name_id = 50;
    b->vars[V_GOLD].type = AGES_DIALOG_TYPE_I32;
    b->vars[V_GOLD].default_bits = 5;
    b->vars[V_ITEMS].name_id = 51;
    b->vars[V_ITEMS].type = AGES_DIALOG_TYPE_I32;
    b->vars[V_ITEMS].default_bits = 2;

    b->entries[0].entry_id = ENTRY_TALK;
    b->entries[0].link_begin = 10;
    b->entries[0].link_count = 1;
    b->entries[1].entry_id = ENTRY_SUB;
    b->entries[1].link_begin = 11;
    b->entries[1].link_count = 1;
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    const ages_dialog_api* api = (const ages_dialog_api*)target->api;
    dialog_blob blob;
    ages_cview view;
    (void)env;
    (void)state;
    build(&blob);
    view.data = &blob;
    view.count = sizeof(blob);
    view.stride = 1;
    view._pad0 = 0;
    return api->asset_register(target->ctx, ASSET_ID, view);
}

static uint32_t roll(talker* t, uint32_t n)
{
    t->lcg = t->lcg * 1664525u + 1013904223u;
    return (t->lcg >> 16) % n;
}

static ages_view command_view(dialog_host* h)
{
    ages_view v;
    v.data = h->cmds;
    v.count = AGES_DIALOG_MAX_CMDS;
    v.stride = sizeof(ages_dialog_cmd);
    v._pad0 = 0;
    return v;
}

static ages_result step(ages_cli_env* env, dialog_host* h, talker* t)
{
    const ages_dialog_api* api = (const ages_dialog_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const ages_view view = command_view(h);
    ages_dialog_instance_info info;
    uint32_t count = 0;

    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    info.version = AGES_DIALOG_INSTANCE_INFO_VERSION;
    TRY(api->instance_info(ctx, t->inst, &info));

    if (roll(t, 16) == 0) { /* the world changes under the conversation */
        ages_dialog_var_write w;
        w.inst = t->inst;
        w.index = roll(t, VAR_COUNT);
        w.bits = roll(t, 8);
        TRY(api->vars_write(ctx, &w, 1));
        if (info.status == AGES_DIALOG_STATUS_WAITING_CHOICE) {
            TRY(api->refresh(ctx, t->inst, &view, &count));
            ages_cli_trace(env, h->cmds, (uint64_t)count * sizeof(h->cmds[0]));
            TRY(api->instance_info(ctx, t->inst, &info));
        }
    }

    if (info.status == AGES_DIALOG_STATUS_WAITING_CHOICE) {
        ages_dialog_choice choices[AGES_DIALOG_MAX_CHOICES + 1];
        uint32_t n = 0, pick, tries;
        TRY(api->choices_read(ctx, t->inst, choices, AGES_DIALOG_MAX_CHOICES + 1, &n));
        ages_cli_trace(env, choices, (uint64_t)n * sizeof(choices[0]));
        if (n == 0) return AGES_ERR_INTERNAL; /* never a soft lock */
        pick = roll(t, n);
        for (tries = 0; tries < n && !choices[pick].available; ++tries)
            pick = (pick + 1) % n;
        TRY(api->choose(ctx, t->inst, info.serial, pick, &view, &count));
    } else if (info.status == AGES_DIALOG_STATUS_WAITING_HOST) {
        ages_dialog_result result;
        const uint32_t what = roll(t, 16);
        memset(&result, 0, sizeof(result));
        if (what == 0) result.type = AGES_DIALOG_RESULT_ABORT;
        else if (what == 1) {
            result.type = AGES_DIALOG_RESULT_ADVANCE_TO;
            result.node_id = 8;
        } else if (what == 2) result.type = AGES_DIALOG_RESULT_PAUSE;
        TRY(api->complete(ctx, t->inst, info.serial, &result, &view, &count));
    } else {
        TRY(api->start(ctx, t->inst, ENTRY_TALK, 0, &view, &count));
    }
    ages_cli_trace(env, h->cmds, (uint64_t)count * sizeof(h->cmds[0]));
    return AGES_OK;
}

static ages_result setup(ages_cli_env* env, void* state)
{
    dialog_host* h = (dialog_host*)state;
    const ages_dialog_api* api = (const ages_dialog_api*)env->system.api;
    for (uint32_t i = 0; i < TALKERS; ++i) {
        h->talkers[i].lcg = 12345u + i * 2654435761u;
        TRY(api->instance_create(env->system.ctx, ASSET_ID, i, i + 1, &h->talkers[i].inst));
    }
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    dialog_host* h = (dialog_host*)state;
    for (uint32_t i = 0; i < TALKERS; ++i)
        TRY(step(env, h, &h->talkers[i]));
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_dialog = {
    "dialog", 0, sizeof(dialog_host), assets, setup, frame, 0,
};
