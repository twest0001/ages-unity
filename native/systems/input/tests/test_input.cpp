// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Tests for the input library, through its function table only. Written from
// docs/systems/input/DESIGN.md and ages_input.h.

#include <stddef.h>
#include <string.h>
#include <vector>

#include "ages/ages_input.h"
#include "ages/core/blob.hpp"
#include "asset_builder.hpp"
#include "../../sobj/tests/test_host.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

using namespace input_test;

namespace {

const ages_plugin_desc* g_desc;
const ages_input_api* g_api;

enum : uint32_t { kW = 1, kS = 2, kShift = 3, kA = 4 };                    // keys
enum : uint32_t { kJump = 10, kMove = 11, kSprint = 12, kShiftHeld = 13 }; // actions
enum : uint32_t { kBase = 100, kTop = 101 };                               // contexts

const uint32_t kStartedTriggered = AGES_INPUT_STARTED | AGES_INPUT_TRIGGERED;

struct World {
    ages_plugin_ctx* ctx = nullptr;
    ages_input_player player = {0};

    World()
    {
        CHECK(g_desc->init(test::host(), &ctx) == AGES_OK);
        const ages_input_key_desc keys[] = {{kW, AGES_INPUT_VALUE_BOOL, 0, 0},
                                            {kS, AGES_INPUT_VALUE_BOOL, 0, 0},
                                            {kShift, AGES_INPUT_VALUE_BOOL, 0, 0},
                                            {kA, AGES_INPUT_VALUE_BOOL, 0, 0}};
        CHECK(g_api->keys_register(ctx, keys, 4) == AGES_OK);
        CHECK(g_api->player_create(ctx, &player) == AGES_OK);
    }
    ~World() { g_desc->shutdown(ctx); }

    ages_result action(uint32_t id, const Action& a)
    {
        const Blob b = a.blob();
        return g_api->action_register(ctx, id, b.data(), b.size());
    }
    ages_result context(uint32_t id, const Context& c)
    {
        const Blob b = c.blob();
        return g_api->context_register(ctx, id, b.data(), b.size());
    }
    // Add and let the rebuild happen with no key held.
    void apply(uint32_t id, int32_t priority = 0)
    {
        CHECK(g_api->player_add_context(ctx, player, id, priority, 0) == AGES_OK);
        step();
    }
    void key(uint32_t id, bool down)
    {
        ages_input_key_event e = {};
        e.key_id = id;
        e.kind = down ? AGES_INPUT_EVENT_PRESS : AGES_INPUT_EVENT_RELEASE;
        CHECK(g_api->player_submit(ctx, player, &e, 1) == AGES_OK);
    }
    void step(float dt = 0.25f) { CHECK(g_api->update(ctx, dt) == AGES_OK); }
    ages_input_action_state state(uint32_t id)
    {
        ages_input_action_state s = {};
        g_api->action_state(ctx, player, id, &s);
        return s;
    }
    uint32_t events(uint32_t id) { return state(id).events; }
};

// One BOOL action on one key with an optional trigger.
void one_key(World& w, const std::vector<ages_input_trigger_def>& triggers = {})
{
    CHECK(w.action(kJump, Action{}) == AGES_OK);
    Context c;
    c.mappings.push_back({kJump, kW, {}, triggers});
    CHECK(w.context(kBase, c) == AGES_OK);
    w.apply(kBase);
}

void test_down_and_events()
{
    World w;
    one_key(w);
    w.key(kW, true);
    w.step();
    CHECK(w.events(kJump) == kStartedTriggered);
    uint32_t n = 0;
    ages_input_event e[4];
    CHECK(g_api->events(w.ctx, e, 4, &n) == AGES_OK && n == 1 && e[0].action_id == kJump);
    CHECK(g_api->events(w.ctx, nullptr, 0, &n) == AGES_ERR_BUFFER_TOO_SMALL && n == 1);
    w.step();
    CHECK(w.events(kJump) == AGES_INPUT_TRIGGERED);
    w.key(kW, false);
    w.step();
    CHECK(w.events(kJump) == AGES_INPUT_COMPLETED);
    w.step();
    CHECK(w.events(kJump) == 0);

    // Pressed and released inside one frame still counts.
    w.key(kW, true);
    w.key(kW, false);
    w.step();
    CHECK(w.events(kJump) == kStartedTriggered);
    w.step();
    CHECK(w.events(kJump) == AGES_INPUT_COMPLETED);

    // Flush releases.
    w.key(kW, true);
    w.step();
    CHECK(g_api->player_flush(w.ctx, w.player) == AGES_OK);
    w.step();
    CHECK(w.events(kJump) == AGES_INPUT_COMPLETED);
}

void test_triggers()
{
    {
        World w;
        one_key(w, {trigger(AGES_INPUT_TRIG_PRESSED)});
        w.key(kW, true);
        w.step();
        CHECK(w.events(kJump) == kStartedTriggered);
        w.step();
        CHECK(w.events(kJump) == AGES_INPUT_COMPLETED);
    }
    {
        World w;
        one_key(w, {trigger(AGES_INPUT_TRIG_RELEASED)});
        w.key(kW, true);
        w.step();
        CHECK(w.events(kJump) == AGES_INPUT_STARTED);
        w.key(kW, false);
        w.step();
        CHECK(w.events(kJump) == AGES_INPUT_TRIGGERED);
    }
    {
        World w;
        one_key(w, {trigger(AGES_INPUT_TRIG_HOLD, 0.5f, AGES_INPUT_TRIG_ONE_SHOT)});
        w.key(kW, true);
        w.step();
        CHECK(w.events(kJump) == AGES_INPUT_STARTED);
        w.step();
        CHECK(w.events(kJump) == AGES_INPUT_TRIGGERED);
        w.step();
        CHECK(w.events(kJump) == AGES_INPUT_COMPLETED);
    }
    {
        World w;
        one_key(w, {trigger(AGES_INPUT_TRIG_TAP, 0.5f)});
        w.key(kW, true);
        w.step();
        CHECK(w.events(kJump) == AGES_INPUT_STARTED);
        w.key(kW, false);
        w.step();
        CHECK(w.events(kJump) == AGES_INPUT_TRIGGERED);
        w.step();
        // Held to exactly the threshold is no longer a tap.
        w.key(kW, true);
        w.step();
        w.step();
        CHECK(w.events(kJump) == AGES_INPUT_CANCELED);
        w.key(kW, false);
        w.step();
        CHECK((w.events(kJump) & AGES_INPUT_TRIGGERED) == 0);
    }
}

void test_accumulation()
{
    for (int32_t mode : {AGES_INPUT_ACCUMULATE_SUM, AGES_INPUT_ACCUMULATE_HIGHEST}) {
        World w;
        Action move;
        move.value_type = AGES_INPUT_VALUE_AXIS1;
        move.accumulation = mode;
        CHECK(w.action(kMove, move) == AGES_OK);
        Context c;
        c.mappings.push_back({kMove, kW, {}, {}});
        c.mappings.push_back({kMove, kS, {modifier(AGES_INPUT_MOD_SCALAR, -0.5f, 1.f, 1.f)}, {}});
        CHECK(w.context(kBase, c) == AGES_OK);
        w.apply(kBase);
        w.key(kW, true);
        w.key(kS, true);
        w.step();
        CHECK(w.state(kMove).value[0] == (mode == AGES_INPUT_ACCUMULATE_SUM ? 0.5f : 1.f));
    }
}

void test_priority_and_chords()
{
    for (uint32_t consume : {AGES_INPUT_ACTION_CONSUME_INPUT, 0u}) {
        World w;
        Action top;
        top.flags = consume;
        CHECK(w.action(kJump, top) == AGES_OK);
        CHECK(w.action(kSprint, Action{}) == AGES_OK);
        Context lo, hi;
        lo.mappings.push_back({kSprint, kW, {}, {}});
        hi.mappings.push_back({kJump, kW, {}, {}});
        CHECK(w.context(kBase, lo) == AGES_OK);
        CHECK(w.context(kTop, hi) == AGES_OK);
        w.apply(kBase, 0);
        w.apply(kTop, 1);
        w.key(kW, true);
        w.step();
        CHECK(w.events(kJump) == kStartedTriggered);
        CHECK(w.events(kSprint) == (consume ? 0u : kStartedTriggered));
    }

    World w;
    CHECK(w.action(kShiftHeld, Action{}) == AGES_OK);
    CHECK(w.action(kSprint, Action{}) == AGES_OK);
    CHECK(w.action(kMove, Action{}) == AGES_OK);
    Context c;
    c.mappings.push_back({kShiftHeld, kShift, {}, {}});
    c.mappings.push_back({kMove, kW, {}, {}});
    c.mappings.push_back({kSprint, kW, {}, {trigger(AGES_INPUT_TRIG_CHORD, 0.f, 0, 0, kShiftHeld)}});
    CHECK(w.context(kBase, c) == AGES_OK);
    w.apply(kBase);
    w.key(kW, true);
    w.step();
    CHECK(w.events(kMove) == kStartedTriggered);
    CHECK((w.events(kSprint) & AGES_INPUT_TRIGGERED) == 0);
    w.key(kShift, true);
    w.step();
    CHECK((w.events(kSprint) & AGES_INPUT_TRIGGERED) != 0);
    CHECK((w.events(kMove) & AGES_INPUT_TRIGGERED) == 0);
}

void test_contexts_and_injection()
{
    World w;
    CHECK(w.action(kJump, Action{}) == AGES_OK);
    Context c;
    c.flags = AGES_INPUT_CONTEXT_COUNT_REGISTRATIONS;
    c.mappings.push_back({kJump, kW, {}, {}});
    CHECK(w.context(kBase, c) == AGES_OK);
    int32_t priority = -1;
    w.apply(kBase, 5);
    w.apply(kBase, 9);
    CHECK(g_api->player_context_priority(w.ctx, w.player, kBase, &priority) == AGES_OK && priority == 5);
    CHECK(g_api->player_remove_context(w.ctx, w.player, kBase, 0) == AGES_OK);
    CHECK(g_api->player_context_priority(w.ctx, w.player, kBase, &priority) == AGES_OK);
    CHECK(g_api->player_remove_context(w.ctx, w.player, kBase, 0) == AGES_OK);
    CHECK(g_api->player_context_priority(w.ctx, w.player, kBase, &priority) == AGES_ERR_NOT_FOUND);
    CHECK(g_api->action_unregister(w.ctx, kJump) == AGES_ERR_STATE);
    CHECK(g_api->context_unregister(w.ctx, kBase) == AGES_OK);
    CHECK(g_api->action_unregister(w.ctx, kJump) == AGES_OK);

    CHECK(w.action(kMove, Action{}) == AGES_OK);
    const ages_input_injection in = {kMove, {1.f, 0.f, 0.f}};
    CHECK(g_api->inject(w.ctx, w.player, &in, 1) == AGES_OK);
    w.step();
    CHECK(w.events(kMove) == kStartedTriggered);
    w.step();
    CHECK(w.events(kMove) == AGES_INPUT_COMPLETED);

    CHECK(g_api->player_destroy(w.ctx, w.player) == AGES_OK);
    CHECK(g_api->player_destroy(w.ctx, w.player) == AGES_ERR_INVALID_HANDLE);
}

void test_bad_blobs()
{
    World w;
    const Blob good = Action{}.blob();
    for (size_t size = 0; size < good.size(); ++size)
        CHECK(g_api->action_register(w.ctx, kJump, good.data(), size) == AGES_ERR_CORRUPT_DATA);
    Action bad;
    bad.value_type = 4;
    CHECK(w.action(kJump, bad) == AGES_ERR_CORRUPT_DATA);
    bad = Action{};
    bad.triggers.push_back(trigger(AGES_INPUT_TRIG_CHORD_BLOCKER));
    CHECK(w.action(kJump, bad) == AGES_ERR_CORRUPT_DATA);
    bad = Action{};
    bad.modifiers.push_back(modifier(AGES_INPUT_MOD_SCALAR, __builtin_nanf("")));
    CHECK(w.action(kJump, bad) == AGES_ERR_CORRUPT_DATA);
    Context c;
    c.mappings.push_back({kMove, kW, {}, {}});
    CHECK(w.context(kBase, c) == AGES_ERR_NOT_FOUND);

    // Every single-byte corruption is either rejected or harmless.
    CHECK(w.action(kJump, Action{}) == AGES_OK);
    Context ok;
    ok.mappings.push_back({kJump, kW, {modifier(AGES_INPUT_MOD_NEGATE)}, {trigger(AGES_INPUT_TRIG_DOWN)}});
    const Blob blob = ok.blob();
    CHECK(g_api->player_add_context(w.ctx, w.player, kBase, 0, 0) == AGES_ERR_NOT_FOUND);
    for (size_t i = 0; i < blob.size(); ++i) {
        for (uint8_t value : {uint8_t(0), uint8_t(0xFF), uint8_t(blob[i] ^ 1u)}) {
            Blob m = blob;
            m[i] = value;
            if (g_api->context_register(w.ctx, kBase, m.data(), m.size()) == AGES_OK) {
                g_api->player_add_context(w.ctx, w.player, kBase, 0, 0);
                w.key(kW, true);
                w.step();
                w.key(kW, false);
                w.step();
            }
        }
    }
}

ages_result AGES_CALL append_blob(void* user, const void* data, uint64_t size)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    static_cast<Blob*>(user)->insert(static_cast<Blob*>(user)->end(), p, p + size);
    return AGES_OK;
}

// The same assets and player in two contexts; the second takes the first's state.
void test_state()
{
    World a, b;
    for (World* w : {&a, &b}) {
        CHECK(w->action(kJump, Action{}) == AGES_OK);
        Context c;
        c.mappings.push_back({kJump, kW, {}, {trigger(AGES_INPUT_TRIG_HOLD, 0.5f, AGES_INPUT_TRIG_ONE_SHOT)}});
        CHECK(w->context(kBase, c) == AGES_OK);
    }
    a.apply(kBase);
    a.key(kW, true);
    a.step();
    CHECK(a.events(kJump) == AGES_INPUT_STARTED);

    Blob state;
    const ages_writer writer = {&state, append_blob};
    CHECK(g_desc->state_save(a.ctx, &writer) == AGES_OK);
    CHECK(g_desc->state_load(b.ctx, state.data(), state.size()) == AGES_OK);
    b.player = a.player;  // handles survive a load

    // The hold continues from where it was: not restarted, not started again.
    for (World* w : {&a, &b}) {
        w->step();
        CHECK(w->events(kJump) == AGES_INPUT_TRIGGERED);
    }

    for (size_t i = 0; i < state.size(); ++i) {
        Blob m = state;
        m[i] ^= 0x41;
        CHECK(g_desc->state_load(b.ctx, m.data(), m.size()) != AGES_OK);  // the CRC covers every byte
    }
}

uint32_t next_random(uint32_t& seed)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

// One to four bytes changed at or after `head`.
Blob corrupt(const Blob& good, size_t head, uint32_t& seed)
{
    Blob m = good;
    for (uint32_t edits = 1 + next_random(seed) % 4; edits; --edits) {
        const size_t at = head + next_random(seed) % (m.size() - head);
        const uint32_t how = next_random(seed) % 3;
        m[at] = how == 0 ? 0x00 : how == 1 ? 0xFF : uint8_t(next_random(seed));
    }
    return m;
}

// The same behind a state blob's header, with the checksum rewritten to match.
Blob mutate(const Blob& good, uint32_t& seed)
{
    const size_t head = sizeof(ages_state_header);
    Blob m = corrupt(good, head, seed);
    const uint32_t crc = ages::crc32(m.data() + head, m.size() - head);
    memcpy(m.data() + offsetof(ages_state_header, crc32), &crc, sizeof crc);
    return m;
}

// Asset blobs have no checksum: every mutation reaches the validator, and what
// it accepts must survive a rebuild and some input.
void test_asset_fuzz()
{
    World w;
    Action hold;
    hold.value_type = AGES_INPUT_VALUE_AXIS1;
    hold.modifiers.push_back(modifier(AGES_INPUT_MOD_NEGATE));
    hold.triggers.push_back(trigger(AGES_INPUT_TRIG_HOLD, 0.5f));
    CHECK(w.action(kShiftHeld, Action{}) == AGES_OK);
    CHECK(w.action(kJump, Action{}) == AGES_OK);
    CHECK(w.action(kMove, hold) == AGES_OK);
    Context c;
    c.mappings.push_back({kShiftHeld, kShift, {}, {}});
    c.mappings.push_back(
        {kJump, kW, {}, {trigger(AGES_INPUT_TRIG_CHORD, 0.f, 0, 0, kShiftHeld)}, 77});
    c.mappings.push_back({kMove, kS, {modifier(AGES_INPUT_MOD_NEGATE)}, {trigger(AGES_INPUT_TRIG_PRESSED)}});
    CHECK(w.context(kBase, c) == AGES_OK);
    w.apply(kBase);

    const auto drive = [&w] {
        for (const bool down : {true, false}) {
            w.key(kShift, down);
            w.key(kW, down);
            w.key(kS, down);
            w.step();
        }
    };
    const Blob action = hold.blob(), context = c.blob();
    uint32_t seed = 0x6A09E667u;
    for (int i = 0; i < 10000; ++i) {
        const Blob m = corrupt(context, 0, seed);
        if (g_api->context_register(w.ctx, kBase, m.data(), m.size()) == AGES_OK) drive();
    }
    CHECK(w.context(kBase, c) == AGES_OK);
    for (int i = 0; i < 10000; ++i) {
        const Blob m = corrupt(action, 0, seed);
        if (g_api->action_register(w.ctx, kMove, m.data(), m.size()) == AGES_OK) drive();
    }
}

// Behind the CRC: with the checksum rewritten, a mutated payload reaches the
// loader's own checks. Each blob is rejected, or loads into a library that still
// saves a blob it accepts and still updates.
void test_state_fuzz()
{
    World w;
    CHECK(w.action(kJump, Action{}) == AGES_OK);
    CHECK(w.action(kMove, Action{}) == AGES_OK);
    Context c;
    c.mappings.push_back({kJump, kW, {}, {trigger(AGES_INPUT_TRIG_HOLD, 0.5f, AGES_INPUT_TRIG_ONE_SHOT)}});
    c.mappings.push_back({kMove, kS, {}, {trigger(AGES_INPUT_TRIG_PRESSED)}});
    CHECK(w.context(kBase, c) == AGES_OK);
    w.apply(kBase);
    ages_input_injection injection = {};
    injection.action_id = kMove;
    injection.value[0] = 1.f;
    CHECK(g_api->inject_start(w.ctx, w.player, &injection) == AGES_OK);
    w.key(kW, true);
    w.step();

    Blob state;
    const ages_writer writer = {&state, append_blob};
    CHECK(g_desc->state_save(w.ctx, &writer) == AGES_OK);
    CHECK(state.size() > sizeof(ages_state_header));

    uint32_t seed = 0x9E3779B9u;
    for (int i = 0; i < 10000; ++i) {
        const Blob m = mutate(state, seed);
        if (g_desc->state_load(w.ctx, m.data(), m.size()) != AGES_OK) continue;

        Blob again;
        const ages_writer rewrite = {&again, append_blob};
        CHECK(g_desc->state_save(w.ctx, &rewrite) == AGES_OK);
        CHECK(g_desc->state_load(w.ctx, again.data(), again.size()) == AGES_OK);
        w.step();
    }
    CHECK(g_desc->state_load(w.ctx, state.data(), state.size()) == AGES_OK);
}

void test_remap_and_conflicts()
{
    World w;
    CHECK(w.action(kJump, Action{}) == AGES_OK);
    CHECK(w.action(kSprint, Action{}) == AGES_OK);
    Context c;
    c.mappings.push_back({kJump, kW, {}, {}, 77});
    c.mappings.push_back({kSprint, kS, {}, {}});
    CHECK(w.context(kBase, c) == AGES_OK);
    w.apply(kBase);

    const ages_input_remap remap = {0, 77, 0, 0, kA};
    CHECK(g_api->remap_set(w.ctx, w.player, &remap) == AGES_OK);
    w.step();
    w.key(kW, true);
    w.step();
    CHECK(w.events(kJump) == 0);
    w.key(kW, false);
    w.key(kA, true);
    w.step();
    CHECK(w.events(kJump) == kStartedTriggered);

    Blob saved;
    const ages_writer writer = {&saved, append_blob};
    CHECK(g_api->remaps_save(w.ctx, w.player, &writer) == AGES_OK);
    CHECK(g_api->remap_reset(w.ctx, w.player, 0, AGES_INPUT_NONE) == AGES_OK);
    uint32_t n = 9;
    CHECK(g_api->remaps(w.ctx, w.player, nullptr, 0, &n) == AGES_OK && n == 0);
    CHECK(g_api->remaps_load(w.ctx, w.player, saved.data(), saved.size()) == AGES_OK);
    CHECK(g_api->remaps(w.ctx, w.player, nullptr, 0, &n) == AGES_ERR_BUFFER_TOO_SMALL && n == 1);

    // The same fuzz for the save-game blob; a rejected one changes nothing.
    uint32_t seed = 0x2545F491u;
    for (int i = 0; i < 10000; ++i) {
        const Blob m = mutate(saved, seed);
        if (g_api->remaps_load(w.ctx, w.player, m.data(), m.size()) == AGES_OK) {
            w.step();
            CHECK(g_api->remaps_load(w.ctx, w.player, saved.data(), saved.size()) == AGES_OK);
        } else {
            CHECK(g_api->remaps(w.ctx, w.player, nullptr, 0, &n) == AGES_ERR_BUFFER_TOO_SMALL && n == 1);
        }
    }

    ages_input_issue issues[8];
    int32_t mappable = 1;
    CHECK(g_api->query_map_key(w.ctx, w.player, kBase, kJump, kS, AGES_INPUT_ISSUE_ALL, issues, 8, &n, &mappable) ==
          AGES_OK);
    CHECK(n == 1 && issues[0].issue == AGES_INPUT_ISSUE_SAME_CONTEXT && issues[0].action_id == kSprint && !mappable);
    CHECK(g_api->query_map_key(w.ctx, w.player, kTop, kJump, kS, AGES_INPUT_ISSUE_ALL, issues, 8, &n, &mappable) ==
          AGES_ERR_NOT_FOUND);
}

}  // namespace

int main()
{
    g_desc = ages_plugin_get(AGES_ABI_MAJOR);
    if (!g_desc) return 1;
    g_api = static_cast<const ages_input_api*>(g_desc->api);

    test::section("input down, event bits, same-frame press, flush", test_down_and_events);
    test::section("input pressed, released, hold and tap", test_triggers);
    test::section("input accumulation", test_accumulation);
    test::section("input priority consumption and chords", test_priority_and_chords);
    test::section("input counted contexts, unregister, injection, handles", test_contexts_and_injection);
    test::section("input corrupt blobs", test_bad_blobs);
    test::section("input state save and load", test_state);
    test::section("input asset blob fuzz", test_asset_fuzz);
    test::section("input state fuzz", test_state_fuzz);
    test::section("input remap, save and conflicts", test_remap_and_conflicts);
    test::section("input no leaks", [] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
