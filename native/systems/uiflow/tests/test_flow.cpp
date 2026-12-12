// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Tests of the uiflow flow behaviour (layers, screens, tree), through the
// function table only. Input and state have their own tests.

#include <vector>

#include "ages/ages_uiflow.h"
#include "../../sobj/tests/test_host.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

const ages_plugin_desc* g_desc;
const ages_uiflow_api* g_api;

struct Ui {
    ages_plugin_ctx* ctx = nullptr;
    ages_uiflow_player player = { 0 };
    std::vector<ages_uiflow_event> events;

    Ui()
    {
        CHECK(g_desc->init(test::host(), &ctx) == AGES_OK);
        ages_uiflow_player_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_UIFLOW_PLAYER_DESC_VERSION;
        d.default_config.mode = AGES_UIFLOW_MODE_ALL;
        d.supported_inputs = 7u;
        CHECK(g_api->player_create(ctx, &d, &player) == AGES_OK);
    }
    ~Ui() { g_desc->shutdown(ctx); }

    ages_uiflow_layer layer(int32_t z, int32_t kind = AGES_UIFLOW_LAYER_STACK, float duration = 0.0f)
    {
        ages_uiflow_layer_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_UIFLOW_LAYER_DESC_VERSION;
        d.z = z;
        d.kind = kind;
        d.transition_duration = duration;
        ages_uiflow_layer h = { 0 };
        CHECK(g_api->layer_create(ctx, player, &d, &h) == AGES_OK);
        return h;
    }
    ages_uiflow_screen screen(uint64_t user, uint32_t flags = 0, int32_t priority = 0, int32_t mode = -1)
    {
        ages_uiflow_screen_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_UIFLOW_SCREEN_DESC_VERSION;
        d.user = user;
        d.flags = flags;
        d.priority = priority;
        if (mode >= 0) {
            d.flags |= AGES_UIFLOW_SCREEN_HAS_INPUT_CONFIG;
            d.config.mode = mode;
        }
        ages_uiflow_screen h = { 0 };
        CHECK(g_api->screen_create(ctx, player, &d, &h) == AGES_OK);
        return h;
    }
    void push(ages_uiflow_layer l, ages_uiflow_screen s) { CHECK(g_api->layer_push(ctx, l, s) == AGES_OK); }
    ages_uiflow_player_info info()
    {
        ages_uiflow_player_info i = {};
        i.size = sizeof(i);
        i.version = AGES_UIFLOW_PLAYER_INFO_VERSION;
        CHECK(g_api->player_info(ctx, player, &i) == AGES_OK);
        return i;
    }
    uint64_t leaf() { return info().leaf.id; }
    bool active(ages_uiflow_screen s)
    {
        ages_uiflow_screen_info i = {};
        i.size = sizeof(i);
        i.version = AGES_UIFLOW_SCREEN_INFO_VERSION;
        CHECK(g_api->screen_info(ctx, s, &i) == AGES_OK);
        return i.active != 0;
    }
    void drain()
    {
        events.clear();
        ages_uiflow_event buffer[16];
        uint32_t n = 0, left = 0;
        do {
            CHECK(g_api->events_drain(ctx, player, buffer, 16, &n, &left) == AGES_OK);
            events.insert(events.end(), buffer, buffer + n);
        } while (left);
    }
    uint32_t seen(int32_t type, ages_uiflow_screen s) const
    {
        uint32_t n = 0;
        for (const ages_uiflow_event& e : events)
            if (e.type == type && e.screen.id == s.id) ++n;
        return n;
    }
};

void test_stack()
{
    Ui ui;
    const ages_uiflow_layer menu = ui.layer(10);
    const ages_uiflow_screen root = ui.screen(1), a = ui.screen(2), b = ui.screen(3);
    CHECK(g_api->layer_set_root(ui.ctx, menu, root) == AGES_OK);
    CHECK(ui.active(root) && ui.leaf() == root.id);
    ui.push(menu, a);
    ui.push(menu, b);
    CHECK(!ui.active(root) && !ui.active(a) && ui.active(b) && ui.leaf() == b.id);
    CHECK(g_api->layer_push(ui.ctx, menu, a) == AGES_UIFLOW_ERR_IN_LAYER);
    ui.drain();
    CHECK(g_api->screen_deactivate(ui.ctx, b) == AGES_OK);
    ui.drain();
    CHECK(ui.seen(AGES_UIFLOW_EV_SCREEN_RELEASED, b) == 1 && ui.seen(AGES_UIFLOW_EV_SCREEN_ACTIVATED, a) == 1);
    CHECK(ui.leaf() == a.id);
    CHECK(g_api->layer_remove(ui.ctx, menu, root) == AGES_ERR_STATE);
    CHECK(g_api->layer_remove(ui.ctx, menu, a) == AGES_OK);
    CHECK(ui.leaf() == root.id);
    ui.push(menu, a);
    ui.push(menu, b);
    CHECK(g_api->layer_remove(ui.ctx, menu, a) == AGES_OK);  // covered: leaves at once
    CHECK(ui.leaf() == b.id);
    CHECK(g_api->layer_clear(ui.ctx, menu) == AGES_OK);
    CHECK(ui.leaf() == root.id && !ui.active(b));
}

void test_queue()
{
    Ui ui;
    const ages_uiflow_layer toasts = ui.layer(5, AGES_UIFLOW_LAYER_QUEUE);
    const ages_uiflow_screen a = ui.screen(1), b = ui.screen(2), c = ui.screen(3);
    ui.push(toasts, a);
    ui.push(toasts, b);
    ui.push(toasts, c);
    CHECK(ui.active(a) && !ui.active(b) && !ui.active(c));
    CHECK(g_api->screen_deactivate(ui.ctx, a) == AGES_OK);
    CHECK(ui.active(b) && !ui.active(c));
    CHECK(g_api->screen_deactivate(ui.ctx, b) == AGES_OK);
    CHECK(ui.active(c));
}

void test_transition()
{
    Ui ui;
    const ages_uiflow_layer menu = ui.layer(10, AGES_UIFLOW_LAYER_STACK, 0.5f);
    const ages_uiflow_screen a = ui.screen(1), b = ui.screen(2);
    ui.push(menu, a);
    CHECK(!ui.active(a));
    CHECK(g_api->tick(ui.ctx, 0.5f) == AGES_OK);
    CHECK(ui.active(a));
    ui.push(menu, b);
    CHECK(!ui.active(a) && !ui.active(b) && ui.leaf() == 0);
    CHECK(g_api->tick(ui.ctx, 0.25f) == AGES_OK);
    ui.drain();
    CHECK(g_api->layer_remove(ui.ctx, menu, b) == AGES_OK);  // retarget back to a
    CHECK(g_api->tick(ui.ctx, 0.25f) == AGES_OK);
    ui.drain();
    CHECK(ui.active(a) && ui.seen(AGES_UIFLOW_EV_SCREEN_RELEASED, b) == 1);
    CHECK(g_api->screen_deactivate(ui.ctx, a) == AGES_OK);
    ui.drain();
    CHECK(ui.seen(AGES_UIFLOW_EV_SCREEN_RELEASED, a) == 0);  // still animating out
    CHECK(g_api->tick(ui.ctx, 1.0f) == AGES_OK);
    ui.drain();
    CHECK(ui.seen(AGES_UIFLOW_EV_SCREEN_RELEASED, a) == 1);
}

void test_nesting()
{
    Ui ui;
    const ages_uiflow_layer menu = ui.layer(10);
    const ages_uiflow_screen page = ui.screen(1);
    const ages_uiflow_screen low = ui.screen(2, AGES_UIFLOW_SCREEN_AUTO_ACTIVATE, 0);
    const ages_uiflow_screen high = ui.screen(3, AGES_UIFLOW_SCREEN_AUTO_ACTIVATE, 5);
    const ages_uiflow_screen deco = ui.screen(4, AGES_UIFLOW_SCREEN_AUTO_ACTIVATE | AGES_UIFLOW_SCREEN_NO_ACTIVATION_FOCUS, 9);
    CHECK(g_api->screen_attach(ui.ctx, page, low) == AGES_OK);
    CHECK(g_api->screen_attach(ui.ctx, page, high) == AGES_OK);
    CHECK(g_api->screen_attach(ui.ctx, page, deco) == AGES_OK);
    CHECK(g_api->screen_attach(ui.ctx, low, page) == AGES_UIFLOW_ERR_CYCLE);
    ui.push(menu, page);
    CHECK(ui.leaf() == high.id);
    CHECK(g_api->screen_deactivate(ui.ctx, high) == AGES_OK);
    CHECK(ui.leaf() == low.id);
    CHECK(g_api->screen_destroy(ui.ctx, low) == AGES_OK);
    CHECK(ui.leaf() == page.id);
    CHECK(g_api->screen_deactivate(ui.ctx, low) == AGES_ERR_INVALID_HANDLE);
}

void test_layers_and_modal()
{
    Ui ui;
    const ages_uiflow_layer hud = ui.layer(0);
    const ages_uiflow_layer modal = ui.layer(20, AGES_UIFLOW_LAYER_STACK, 0.5f);
    const ages_uiflow_screen game = ui.screen(1, 0, 0, AGES_UIFLOW_MODE_GAME);
    const ages_uiflow_screen confirm = ui.screen(2, AGES_UIFLOW_SCREEN_MODAL, 0, AGES_UIFLOW_MODE_MENU);
    ui.push(hud, game);
    CHECK(ui.leaf() == game.id && ui.info().config.mode == AGES_UIFLOW_MODE_GAME);
    ui.push(modal, confirm);
    CHECK(ui.leaf() == 0);  // blocked while the modal screen comes in
    CHECK(ui.info().config.mode == AGES_UIFLOW_MODE_GAME);  // unchanged meanwhile
    CHECK(g_api->tick(ui.ctx, 0.5f) == AGES_OK);
    CHECK(ui.leaf() == confirm.id && ui.info().config.mode == AGES_UIFLOW_MODE_MENU);
    CHECK(g_api->screen_deactivate(ui.ctx, confirm) == AGES_OK);
    CHECK(g_api->tick(ui.ctx, 0.5f) == AGES_OK);
    CHECK(ui.leaf() == game.id && ui.info().config.mode == AGES_UIFLOW_MODE_GAME);
}

void test_back_focus_config()
{
    Ui ui;
    const ages_uiflow_layer menu = ui.layer(10);
    const ages_uiflow_screen a = ui.screen(1, 0, 0, AGES_UIFLOW_MODE_MENU);
    const ages_uiflow_screen b = ui.screen(2, AGES_UIFLOW_SCREEN_BACK_HANDLER);
    const ages_uiflow_screen asks =
        ui.screen(3, AGES_UIFLOW_SCREEN_BACK_HANDLER | AGES_UIFLOW_SCREEN_HOST_HANDLES_BACK);
    const ages_uiflow_screen child = ui.screen(4, AGES_UIFLOW_SCREEN_AUTO_ACTIVATE);
    ui.push(menu, a);
    CHECK(g_api->screen_back(ui.ctx, a) == AGES_ERR_STATE);
    CHECK(g_api->screen_attach(ui.ctx, a, child) == AGES_OK);
    CHECK(ui.leaf() == child.id && ui.info().config.mode == AGES_UIFLOW_MODE_MENU);  // inherited
    CHECK(g_api->screen_focus_set(ui.ctx, child, 77) == AGES_OK);
    ui.push(menu, b);
    CHECK(ui.info().config.mode == AGES_UIFLOW_MODE_ALL);  // default
    ui.drain();
    CHECK(g_api->screen_back(ui.ctx, b) == AGES_OK);
    ui.drain();
    CHECK(ui.leaf() == child.id);
    bool token = false;
    for (const ages_uiflow_event& e : ui.events)
        if (e.type == AGES_UIFLOW_EV_LEAF_CHANGED && e.screen.id == child.id) token = e.user == 77;
    CHECK(token);
    ui.push(menu, asks);
    ui.drain();
    CHECK(g_api->screen_back(ui.ctx, asks) == AGES_OK);
    ui.drain();
    CHECK(ui.seen(AGES_UIFLOW_EV_BACK_REQUESTED, asks) == 1 && ui.active(asks));
}

void test_event_overflow()
{
    Ui ui;
    const ages_uiflow_screen s = ui.screen(1);
    for (uint32_t i = 0; i < AGES_UIFLOW_MAX_EVENTS; ++i) {
        CHECK(g_api->screen_activate(ui.ctx, s) == AGES_OK);
        CHECK(g_api->screen_deactivate(ui.ctx, s) == AGES_OK);
    }
    CHECK(ui.info().flags & AGES_UIFLOW_PLAYER_EVENTS_LOST);
    CHECK(ui.info().pending_events == AGES_UIFLOW_MAX_EVENTS);
    ui.drain();
    CHECK(ui.info().flags == 0 && ui.info().pending_events == 0);
}

}  // namespace

int main()
{
    g_desc = ages_plugin_get(AGES_ABI_MAJOR);
    if (!g_desc) return 1;
    g_api = static_cast<const ages_uiflow_api*>(g_desc->api);
    test::section("uiflow.stack", test_stack);
    test::section("uiflow.queue", test_queue);
    test::section("uiflow.transition", test_transition);
    test::section("uiflow.nesting", test_nesting);
    test::section("uiflow.layers_modal", test_layers_and_modal);
    test::section("uiflow.back_focus_config", test_back_focus_config);
    test::g_quiet = true;
    test::section("uiflow.event_overflow", test_event_overflow);
    test::section("uiflow.leaks", [] { CHECK(test::g_live == 0); });
    return test::g_failures ? 1 : 0;
}
