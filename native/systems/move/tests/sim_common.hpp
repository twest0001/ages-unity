// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the simulation tests: a context for any host space, a movement set
// with all four modes, a toy world built per test, and a tick loop that answers
// queries through the provider. Distances are metres along the host's right, up
// and forward, so a test reads the same in every space.
#pragma once

#include <math.h>
#include <string.h>

#include <vector>

#include "ages/ages_move.h"
#include "ages/epic/ages_move_defs.h"
#include "../../../hosts/cli/move_toyworld.h"
#include "../../sobj/tests/test_host.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

#define NEAR(value, expected, tolerance)                                                                 \
    do {                                                                                                 \
        const double v_ = (value), e_ = (expected), t_ = (tolerance);                                    \
        if (!(fabs(v_ - e_) <= t_)) {                                                                    \
            if (test::g_failures < 30)                                                                   \
                printf("  %s:%d: %s = %.5f, expected %.5f +- %.5f\n", __FILE__, __LINE__, #value, v_, e_, t_); \
            ++test::g_failures;                                                                          \
        }                                                                                                \
    } while (0)

namespace sim_rig {

constexpr uint64_t kSet = 11;
constexpr double kRadius = 0.34;
constexpr double kHalf = 0.88;

inline const ages_plugin_desc* desc() { return ages_plugin_get(AGES_ABI_MAJOR); }
inline const ages_move_api* api() { return static_cast<const ages_move_api*>(desc()->api); }

struct Config {
    ages_move_common_settings common;
    ages_move_stance_settings stance;
    ages_move_walking_settings walking;
    ages_move_falling_settings falling;
    ages_move_flying_settings flying;
    ages_move_nav_walking_settings nav;
    std::vector<ages_move_curve_desc> curves;
    double tick_seconds = 1.0 / 60.0;
    uint32_t character_flags = AGES_MOVE_CHAR_HANDLE_JUMP | AGES_MOVE_CHAR_HANDLE_STANCE;
};

template <class S>
void defaults(ages_plugin_ctx* ctx, int32_t kind, S& s)
{
    memset(&s, 0, sizeof(s));
    s.size = sizeof(s);
    CHECK(api()->settings_default(ctx, kind, &s) == AGES_OK);
}

struct Input {
    double right = 0, forward = 0;  // directional intent
    uint32_t flags = 0;
};

struct Rig {
    ages_space space;
    ages_host_api host;
    ages_plugin_ctx* ctx = nullptr;
    toy_world toy;
    ages_move_world world = {0};
    Config config;
    std::vector<ages_move_character> characters;
    std::vector<ages_move_event> events;  // of the last tick
    std::vector<ages_move_body_pose> bodies;
    int64_t tick_number = 0;

    explicit Rig(const ages_space& s = *test::host()->space) : space(s), host(*test::host())
    {
        host.space = &space;
        CHECK(desc()->init(&host, &ctx) == AGES_OK);
        toy_init(&toy, &space);
        defaults(ctx, AGES_MOVE_SETTINGS_COMMON, config.common);
        defaults(ctx, AGES_MOVE_SETTINGS_STANCE, config.stance);
        defaults(ctx, AGES_MOVE_MODE_WALKING, config.walking);
        defaults(ctx, AGES_MOVE_MODE_FALLING, config.falling);
        defaults(ctx, AGES_MOVE_MODE_FLYING, config.flying);
        defaults(ctx, AGES_MOVE_MODE_NAV_WALKING, config.nav);
    }
    ~Rig() { desc()->shutdown(ctx); }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    // Metres to a position in host units.
    ages_vec3 point(double right, double up, double forward) const { return toy_to(toy_point(&toy, right, up, forward)); }
    ages_vec3 direction(double right, double forward) const
    {
        return ages_vec3{float(space.right.x * right + space.forward.x * forward),
                         float(space.right.y * right + space.forward.y * forward),
                         float(space.right.z * right + space.forward.z * forward)};
    }
    // Components of a world vector, in metres.
    double along(const ages_vec3& v, const ages_vec3& axis) const
    {
        return (double(v.x) * axis.x + double(v.y) * axis.y + double(v.z) * axis.z) * space.meters_per_unit;
    }
    double right_of(const ages_vec3& v) const { return along(v, space.right); }
    double up_of(const ages_vec3& v) const { return along(v, space.up); }
    double forward_of(const ages_vec3& v) const { return along(v, space.forward); }

    void floor_slab() { toy_add_box(&toy, 0, -0.5, 0, 40, 0.5, 40, 0); }

    // Cooks the set and creates the world. Call after changing config.
    void build()
    {
        ages_move_mode_desc modes[4] = {};
        const char* names[4] = {"walking", "falling", "flying", "navwalking"};
        const int32_t kinds[4] = {AGES_MOVE_MODE_WALKING, AGES_MOVE_MODE_FALLING, AGES_MOVE_MODE_FLYING,
                                  AGES_MOVE_MODE_NAV_WALKING};
        const void* settings[4] = {&config.walking, &config.falling, &config.flying, &config.nav};
        for (int i = 0; i < 4; ++i) {
            modes[i].name_id = ages_name_id(names[i]);
            modes[i].kind = kinds[i];
            modes[i].settings = settings[i];
        }
        ages_move_set_desc set = {};
        set.size = sizeof(set);
        set.version = AGES_MOVE_SET_DESC_VERSION;
        set.modes = modes;
        set.mode_count = 4;
        set.default_mode = ages_name_id("falling");
        set.common_settings = &config.common;
        set.stance_settings = &config.stance;
        set.curves = config.curves.empty() ? nullptr : config.curves.data();
        set.curve_count = uint32_t(config.curves.size());
        test::Bytes blob;
        const ages_writer w = {&blob, test::write_bytes};
        CHECK(api()->set_cook(ctx, &set, &w) == AGES_OK);
        const ages_cview v = {blob.data(), blob.size(), 1, 0};
        CHECK(api()->asset_register(ctx, kSet, v) == AGES_OK);

        ages_move_world_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_MOVE_WORLD_DESC_VERSION;
        d.tick_seconds = config.tick_seconds;
        d.history_capacity = 4;
        d.max_query_rounds = AGES_MOVE_MAX_QUERY_ROUNDS;
        CHECK(api()->world_create(ctx, &d, &world) == AGES_OK);
        const ages_move_query_provider p = {&toy, toy_provider};
        CHECK(api()->world_set_query_provider(ctx, world, &p) == AGES_OK);
    }

    // A character with its feet at (right, up, forward).
    ages_move_character spawn(double right, double up, double forward, const char* mode = "walking")
    {
        ages_move_character_desc c = {};
        c.size = sizeof(c);
        c.version = AGES_MOVE_CHARACTER_DESC_VERSION;
        c.set_id = kSet;
        c.capsule.radius = float(kRadius / space.meters_per_unit);
        c.capsule.half_height = float(kHalf / space.meters_per_unit);
        c.flags = config.character_flags;
        c.position = point(right, up + kHalf + 0.0215, forward);
        c.start_mode = ages_name_id(mode);
        c.orientation.w = 1.0f;
        ages_move_character h = {0};
        CHECK(api()->character_create(ctx, world, &c, &h) == AGES_OK);
        characters.push_back(h);
        return h;
    }

    // One tick, every character with the same input.
    void tick(const Input& in = Input())
    {
        for (const ages_move_character c : characters) {
            ages_move_input_write w = {};
            w.character = c;
            w.tick = AGES_MOVE_NO_TICK;
            w.input.move_input_type = AGES_MOVE_INPUT_DIRECTIONAL;
            w.input.move_input = direction(in.right, in.forward);
            w.input.flags = in.flags;
            CHECK(api()->inputs_write(ctx, &w, 1) == AGES_OK);
        }
        if (!bodies.empty())
            CHECK(api()->bodies_write(ctx, world, AGES_MOVE_NO_TICK, bodies.data(), uint32_t(bodies.size())) == AGES_OK);
        uint32_t n = 0;
        CHECK(api()->tick_begin(ctx, world, tick_number, 0, &n) == AGES_OK);
        std::vector<ages_move_query> queries(size_t(n) * AGES_MOVE_MAX_QUERIES_PER_ROUND + 1);
        const ages_view v = {queries.data(), queries.size(), sizeof(ages_move_query), 0};
        const ages_move_step_packet p = {world, 0, 0, &v};
        uint32_t emitted = 0;
        CHECK(api()->step_range(ctx, &p, 0, n, &emitted) == AGES_OK);
        CHECK(emitted == 0);  // the provider answers everything
        events.assign(size_t(n) * AGES_MOVE_MAX_EVENTS_PER_TICK + 1, ages_move_event{});
        const ages_view ev = {events.data(), events.size(), sizeof(ages_move_event), 0};
        uint32_t count = 0;
        CHECK(api()->tick_end(ctx, world, &ev, &count) == AGES_OK);
        events.resize(count);
        for (const ages_move_event& e : events) CHECK(e.kind != AGES_MOVE_EVENT_QUERY_BUDGET);
        ++tick_number;
    }
    void ticks(int count, const Input& in = Input())
    {
        for (int i = 0; i < count; ++i) tick(in);
    }

    ages_move_sync_state state(size_t i = 0)
    {
        std::vector<ages_move_sync_state> s(characters.size());
        const ages_view v = {s.data(), s.size(), sizeof(ages_move_sync_state), 0};
        CHECK(api()->sync_states(ctx, world, &v) == AGES_OK);
        return s[i];
    }
    // Where the feet are (the capsule's lowest point), in metres.
    double feet(size_t i = 0, double half = kHalf) { return up_of(state(i).position) - half; }
    double right(size_t i = 0) { return right_of(state(i).position); }
    double forward(size_t i = 0) { return forward_of(state(i).position); }
    bool in_mode(const char* name, size_t i = 0) { return state(i).mode == ages_name_id(name); }

    int count_events(int32_t kind) const
    {
        int n = 0;
        for (const ages_move_event& e : events)
            if (e.kind == kind) ++n;
        return n;
    }

    uint32_t command(int32_t type, int32_t kind, const void* params, size_t i = 0, uint32_t tag = 0,
                     const char* mode = nullptr, uint32_t flags = 0, uint32_t target = 0)
    {
        ages_move_command c = {};
        c.character = characters[i];
        c.tick = AGES_MOVE_NO_TICK;
        c.type = type;
        c.kind = kind;
        c.params = params;
        c.tag = tag;
        c.mode = mode ? ages_name_id(mode) : 0;
        c.flags = flags;
        c.target = target;
        uint32_t id = 0;
        CHECK(api()->commands_queue(ctx, &c, 1, &id) == AGES_OK);
        return id;
    }
};

template <class P>
P params(float duration = 0.0f, int32_t mix = AGES_MOVE_MIX_OVERRIDE_VELOCITY, uint32_t priority = 0)
{
    P p;
    memset(&p, 0, sizeof(p));
    p.size = sizeof(p);
    p.version = AGES_MOVE_DEFS_VERSION;
    p.common.duration = duration;
    p.common.mix_mode = mix;
    p.common.priority = priority;
    return p;
}

template <class P>
P plain_params()
{
    P p;
    memset(&p, 0, sizeof(p));
    p.size = sizeof(p);
    p.version = AGES_MOVE_DEFS_VERSION;
    return p;
}

}  // namespace sim_rig
