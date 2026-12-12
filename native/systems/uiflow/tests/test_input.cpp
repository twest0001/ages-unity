// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Tests of the uiflow input behaviour (catalog, bindings, routing, holds, input
// method, action bar), through the function table only.
// GCC 15 reports a false out-of-bounds fill inside std::vector::resize (shared mutate helper).
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Warray-bounds"
#pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif
#include <vector>

#include "../../sobj/tests/test_host.hpp"
#include "uiflow_fixture.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace {

const ages_plugin_desc* g_desc;
const ages_uiflow_api* g_api;

// A player in menu mode with one screen on one layer, and the fixture catalog.
struct Ui {
    ages_plugin_ctx* ctx = nullptr;
    fix_session s;
    ages_uiflow_screen screen = { 0 };
    std::vector<ages_uiflow_event> events;

    Ui()
    {
        CHECK(g_desc->init(test::host(), &ctx) == AGES_OK);
        CHECK(fix_register(g_api, ctx) == AGES_OK);
        CHECK(fix_setup(g_api, ctx, &s) == AGES_OK);
        CHECK(fix_screen(g_api, ctx, &s, 9, 0, AGES_UIFLOW_MODE_MENU, &screen) == AGES_OK);
        CHECK(g_api->layer_push(ctx, s.game, screen) == AGES_OK);
    }
    ~Ui() { g_desc->shutdown(ctx); }

    ages_uiflow_binding bind(ages_uiflow_screen on, uint64_t user, uint32_t flags = AGES_UIFLOW_BIND_CONSUME,
                             int32_t priority = 0, int32_t event = AGES_UIFLOW_KEY_PRESSED,
                             const char* action = "Confirm")
    {
        ages_uiflow_binding_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_UIFLOW_BINDING_DESC_VERSION;
        d.screen = on;
        d.user = user;
        d.action_id = ages_name_id(action);
        d.flags = flags;
        d.priority = priority;
        d.input_mode = AGES_UIFLOW_MODE_MENU;
        d.key_event = event;
        ages_uiflow_binding h = { 0 };
        CHECK(g_api->binding_add(ctx, s.player, &d, &h) == AGES_OK);
        return h;
    }
    void drain()
    {
        ages_uiflow_event buffer[16];
        uint32_t n = 0, left = 0;
        do {
            CHECK(g_api->events_drain(ctx, s.player, buffer, 16, &n, &left) == AGES_OK);
            events.insert(events.end(), buffer, buffer + n);
        } while (left);
    }
    int32_t key(const char* name, int32_t type, int32_t event)
    {
        ages_uiflow_key_event e = {};
        e.key_id = ages_name_id(name);
        e.input_type = type;
        e.event = event;
        int32_t route = -1;
        CHECK(g_api->input_key(ctx, s.player, &e, &route) == AGES_OK);
        drain();
        return route;
    }
    int32_t enter(int32_t event = AGES_UIFLOW_KEY_PRESSED) { return key("kb/enter", AGES_UIFLOW_INPUT_KBM, event); }
    int32_t south(int32_t event) { return key("pad/south", AGES_UIFLOW_INPUT_GAMEPAD, event); }
    void tick(float seconds)
    {
        for (float t = 0.0f; t < seconds - 0.001f; t += FIX_DT) CHECK(g_api->tick(ctx, FIX_DT) == AGES_OK);
        drain();
    }
    uint32_t fired(uint64_t user) const
    {
        uint32_t n = 0;
        for (const ages_uiflow_event& e : events)
            if (e.type == AGES_UIFLOW_EV_ACTION_FIRED && e.user == user) ++n;
        return n;
    }
    int32_t input_type()
    {
        ages_uiflow_player_info i = {};
        i.size = sizeof(i);
        i.version = AGES_UIFLOW_PLAYER_INFO_VERSION;
        CHECK(g_api->player_info(ctx, s.player, &i) == AGES_OK);
        return i.input_type;
    }
};

void test_routing()
{
    Ui ui;
    ui.bind(ui.screen, 1);
    ui.bind(ui.screen, 2, AGES_UIFLOW_BIND_CONSUME, 5);
    ui.bind(ui.screen, 3, AGES_UIFLOW_BIND_CONSUME, 0, AGES_UIFLOW_KEY_RELEASED);
    CHECK(ui.enter() == AGES_UIFLOW_ROUTE_HANDLED);
    CHECK(ui.fired(2) == 1 && ui.fired(1) == 0);
    CHECK(ui.enter(AGES_UIFLOW_KEY_RELEASED) == AGES_UIFLOW_ROUTE_HANDLED);
    CHECK(ui.fired(3) == 1);
    CHECK(ui.key("kb/q", AGES_UIFLOW_INPUT_KBM, AGES_UIFLOW_KEY_PRESSED) == AGES_UIFLOW_ROUTE_BLOCK_GAME);

    // A child comes before its parent.
    ages_uiflow_screen child = { 0 };
    CHECK(fix_screen(g_api, ui.ctx, &ui.s, 8, AGES_UIFLOW_SCREEN_AUTO_ACTIVATE, AGES_UIFLOW_MODE_MENU, &child) ==
          AGES_OK);
    CHECK(g_api->screen_attach(ui.ctx, ui.screen, child) == AGES_OK);
    ui.bind(child, 4);
    ui.enter();
    CHECK(ui.fired(4) == 1 && ui.fired(2) == 1);

    // A persistent binding comes before every screen.
    ages_uiflow_screen none = { 0 };
    ui.bind(none, 5, AGES_UIFLOW_BIND_CONSUME | AGES_UIFLOW_BIND_PERSISTENT);
    ui.enter();
    CHECK(ui.fired(5) == 1 && ui.fired(4) == 1);
}

void test_hold()
{
    Ui ui;
    ui.bind(ui.screen, 1);  // pad/south is a 0.5 s hold, enter a press
    CHECK(ui.south(AGES_UIFLOW_KEY_PRESSED) == AGES_UIFLOW_ROUTE_HANDLED);
    ui.tick(0.4f);
    CHECK(ui.fired(1) == 0);
    ui.tick(0.1f);
    CHECK(ui.fired(1) == 1);
    ui.south(AGES_UIFLOW_KEY_RELEASED);
    CHECK(ui.fired(1) == 1);

    // Released early, held again during the rollback: it resumes.
    ui.south(AGES_UIFLOW_KEY_PRESSED);
    ui.tick(0.3f);
    ui.south(AGES_UIFLOW_KEY_RELEASED);
    ui.tick(0.05f);
    ui.south(AGES_UIFLOW_KEY_PRESSED);
    ui.tick(0.32f);  // 0.4 of the bar was left; from empty it would take 0.5 s
    CHECK(ui.fired(1) == 2);
}

void test_hold_release_unseen()
{
    Ui ui;
    ui.bind(ui.screen, 1);
    ui.south(AGES_UIFLOW_KEY_PRESSED);
    ui.tick(0.1f);
    // The release is swallowed by a filter: the hold must still end.
    CHECK(g_api->input_filter_set(ui.ctx, ui.s.player, AGES_UIFLOW_INPUT_GAMEPAD, 7, 1) == AGES_OK);
    ui.south(AGES_UIFLOW_KEY_RELEASED);
    ui.tick(1.0f);
    CHECK(ui.fired(1) == 0);
}

void test_generated_press()
{
    Ui ui;
    ui.bind(ui.screen, 1, AGES_UIFLOW_BIND_CONSUME | AGES_UIFLOW_BIND_FORCE_HOLD, 5);
    ui.bind(ui.screen, 2);
    CHECK(ui.enter() == AGES_UIFLOW_ROUTE_HANDLED);
    ui.tick(0.1f);
    CHECK(ui.fired(1) == 0 && ui.fired(2) == 0);
    // Let go at once: the press binding behind the hold gets the press.
    CHECK(ui.enter(AGES_UIFLOW_KEY_RELEASED) == AGES_UIFLOW_ROUTE_HANDLED);
    ui.tick(1.0f);
    CHECK(ui.fired(2) == 1 && ui.fired(1) == 0);
}

void test_input_method()
{
    Ui ui;
    CHECK(ui.input_type() == AGES_UIFLOW_INPUT_KBM);
    ui.south(AGES_UIFLOW_KEY_PRESSED);
    CHECK(ui.input_type() == AGES_UIFLOW_INPUT_GAMEPAD);

    CHECK(g_api->input_lock_set(ui.ctx, ui.s.player, 1, AGES_UIFLOW_INPUT_KBM, 1) == AGES_OK);
    CHECK(ui.input_type() == AGES_UIFLOW_INPUT_KBM);
    CHECK(g_api->input_lock_set(ui.ctx, ui.s.player, 1, AGES_UIFLOW_INPUT_KBM, 0) == AGES_OK);
    CHECK(ui.input_type() == AGES_UIFLOW_INPUT_GAMEPAD);

    CHECK(g_api->input_filter_set(ui.ctx, ui.s.player, AGES_UIFLOW_INPUT_KBM, 7, 1) == AGES_OK);
    CHECK(ui.enter() == AGES_UIFLOW_ROUTE_HANDLED);
    CHECK(ui.input_type() == AGES_UIFLOW_INPUT_GAMEPAD);
    CHECK(g_api->input_filter_set(ui.ctx, ui.s.player, AGES_UIFLOW_INPUT_KBM, 7, 0) == AGES_OK);

    // Thrashing: more than 30 quick changes lock keyboard and mouse for a second.
    int32_t blocked = 0;
    for (int i = 0; i < 80; ++i) {
        const int32_t type = (i & 1) ? AGES_UIFLOW_INPUT_GAMEPAD : AGES_UIFLOW_INPUT_KBM;
        CHECK(g_api->input_pointer(ui.ctx, ui.s.player, type, 1.0f, &blocked) == AGES_OK);
        CHECK(g_api->tick(ui.ctx, FIX_DT) == AGES_OK);
        ui.drain();
    }
    CHECK(ui.input_type() == AGES_UIFLOW_INPUT_KBM);
    ui.tick(1.1f);
    CHECK(g_api->input_pointer(ui.ctx, ui.s.player, AGES_UIFLOW_INPUT_GAMEPAD, 1.0f, &blocked) == AGES_OK);
    CHECK(ui.input_type() == AGES_UIFLOW_INPUT_GAMEPAD);
}

void test_action_bar()
{
    Ui ui;
    ages_uiflow_screen back = { 0 };
    CHECK(fix_screen(g_api, ui.ctx, &ui.s, 6, AGES_UIFLOW_SCREEN_BACK_HANDLER | AGES_UIFLOW_SCREEN_BACK_IN_ACTION_BAR,
                     AGES_UIFLOW_MODE_MENU, &back) == AGES_OK);
    CHECK(g_api->layer_push(ui.ctx, ui.s.game, back) == AGES_OK);
    ui.bind(back, 1, AGES_UIFLOW_BIND_SHOW_IN_BAR);
    ui.bind(back, 2, AGES_UIFLOW_BIND_SHOW_IN_BAR);  // same action: listed once
    ages_uiflow_bar_entry bar[8];
    uint32_t n = 0;
    CHECK(g_api->action_bar(ui.ctx, ui.s.player, bar, 8, &n) == AGES_OK);
    CHECK(n == 2 && bar[0].user == 1 && (bar[1].flags & AGES_UIFLOW_BAR_BACK));
    CHECK(g_api->action_bar(ui.ctx, ui.s.player, bar, 1, &n) == AGES_ERR_BUFFER_TOO_SMALL && n == 2);

    uint32_t key = 0, glyph = 0;
    CHECK(g_api->input_hardware(ui.ctx, ui.s.player, ages_name_id("DualSenseGamepadHID")) == AGES_OK);
    ui.south(AGES_UIFLOW_KEY_PRESSED);
    CHECK(g_api->glyph(ui.ctx, ui.s.player, ages_name_id("Confirm"), &key, &glyph) == AGES_OK);
    // No glyph for this family: the common one.
    CHECK(key == ages_name_id("pad/south") && glyph == ages_name_id("glyph/south"));
}

void test_catalog_fuzz()
{
    ages_plugin_ctx* ctx = nullptr;
    CHECK(g_desc->init(test::host(), &ctx) == AGES_OK);
    uint8_t blob[FIX_CATALOG_SIZE];
    fix_catalog(blob);
    const test::Bytes good(blob, blob + sizeof(blob));
    test::Random rng(11);
    for (uint32_t i = 0; i < 10000; ++i) {
        const test::Bytes bad = test::mutate(good, rng);
        ages_cview view = {};
        view.data = bad.data();
        view.count = bad.size();
        view.stride = 1;
        const ages_result r = g_api->catalog_register(ctx, 1 + i % 4, view);
        CHECK(r == AGES_OK || r == AGES_ERR_CORRUPT_DATA || r == AGES_ERR_INVALID_ARG);
    }
    g_desc->shutdown(ctx);
}

}  // namespace

int main()
{
    g_desc = ages_plugin_get(AGES_ABI_MAJOR);
    if (!g_desc) return 1;
    g_api = static_cast<const ages_uiflow_api*>(g_desc->api);
    test::g_quiet = true;
    test::section("uiflow.routing", test_routing);
    test::section("uiflow.hold", test_hold);
    test::section("uiflow.hold_release_unseen", test_hold_release_unseen);
    test::section("uiflow.generated_press", test_generated_press);
    test::section("uiflow.input_method", test_input_method);
    test::section("uiflow.action_bar", test_action_bar);
    test::section("uiflow.catalog_fuzz", test_catalog_fuzz);
    test::section("uiflow.leaks", [] { CHECK(test::g_live == 0); });
    return test::g_failures ? 1 : 0;
}
