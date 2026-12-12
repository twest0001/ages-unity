// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the runtime tests: a context with its host, movement sets, worlds,
// and the host side of the tick loop over the toy collision world.
#pragma once

#include <string.h>

#include <algorithm>
#include <vector>

#include "ages/ages_move.h"
#include "../../../hosts/cli/move_toyworld.h"
#include "../../sobj/tests/test_host.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace rig {

using test::Bytes;

constexpr uint64_t kSet = 7;
constexpr uint64_t kPlatform = 100;

inline const ages_plugin_desc* desc() { return ages_plugin_get(AGES_ABI_MAJOR); }
inline const ages_move_api* api() { return static_cast<const ages_move_api*>(desc()->api); }

// A walking / falling / flying set. `bump` changes the bytes of the blob.
inline Bytes cook_set(ages_plugin_ctx* ctx, float bump = 0.0f)
{
    ages_move_mode_desc modes[3] = {};
    modes[0].name_id = ages_name_id("walking");
    modes[0].kind = AGES_MOVE_MODE_WALKING;
    modes[1].name_id = ages_name_id("falling");
    modes[1].kind = AGES_MOVE_MODE_FALLING;
    modes[2].name_id = ages_name_id("flying");
    modes[2].kind = AGES_MOVE_MODE_FLYING;
    float samples[6] = {0.0f, 1.0f + bump, 0.5f, 1.0f, 0.25f, 0.0f};
    ages_move_curve_desc curves[2] = {};
    curves[0].id = 3;
    curves[0].components = 1;
    curves[0].sample_count = 3;
    curves[0].t1 = 1.0f;
    curves[0].samples = samples;
    curves[1].id = 4;
    curves[1].components = 3;
    curves[1].sample_count = 2;
    curves[1].t1 = 1.0f;
    curves[1].samples = samples;
    ages_move_set_desc set = {};
    set.size = sizeof(set);
    set.version = AGES_MOVE_SET_DESC_VERSION;
    set.modes = modes;
    set.mode_count = 3;
    set.default_mode = ages_name_id("falling");
    set.curves = curves;
    set.curve_count = 2;
    Bytes blob;
    const ages_writer w = {&blob, test::write_bytes};
    CHECK(api()->set_cook(ctx, &set, &w) == AGES_OK);
    return blob;
}

inline ages_result add_set(ages_plugin_ctx* ctx, uint64_t id, const Bytes& blob)
{
    const ages_cview v = {blob.data(), blob.size(), 1, 0};
    return api()->asset_register(ctx, id, v);
}

struct Options {
    int32_t speculation = AGES_MOVE_SPECULATE_PREVIOUS_TICK;
    uint32_t flags = AGES_MOVE_WORLD_CHARACTER_COLLISION;
    uint32_t rounds = AGES_MOVE_MAX_QUERY_ROUNDS;
    uint32_t history = 16;
    bool provider = false;
    uint32_t split = 64;  // characters per range
};

struct Stats {
    std::vector<uint32_t> batches;  // host query batches, per tick
    uint64_t queries = 0;
    uint32_t budget = 0;
};

struct Rig {
    ages_plugin_ctx* ctx = nullptr;
    toy_world toy;
    uint32_t platform = 0;
    ages_move_world world = {0};
    std::vector<ages_move_character> characters;
    Options options;
    Stats stats;
    std::vector<ages_move_event> events;  // of the last tick
    std::vector<ages_move_query> queries;
    std::vector<ages_move_query_result> results;
    int64_t tick_number = 0;

    explicit Rig(const Options& o = Options()) : options(o)
    {
        CHECK(desc()->init(test::host(), &ctx) == AGES_OK);
        platform = toy_playground(&toy, test::host()->space, kPlatform);
        CHECK(add_set(ctx, kSet, cook_set(ctx)) == AGES_OK);
    }
    ~Rig() { desc()->shutdown(ctx); }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    void make_world()
    {
        ages_move_world_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_MOVE_WORLD_DESC_VERSION;
        d.tick_seconds = 1.0 / 60.0;
        d.flags = options.flags;
        d.history_capacity = options.history;
        d.max_query_rounds = options.rounds;
        d.speculation = options.speculation;
        CHECK(api()->world_create(ctx, &d, &world) == AGES_OK);
        if (options.provider) attach_provider();
    }
    void attach_provider()
    {
        const ages_move_query_provider p = {&toy, toy_provider};
        CHECK(api()->world_set_query_provider(ctx, world, &p) == AGES_OK);
    }

    static ages_move_character_desc character_desc(const toy_world& t, double right, double up, double forward)
    {
        ages_move_character_desc c = {};
        c.size = sizeof(c);
        c.version = AGES_MOVE_CHARACTER_DESC_VERSION;
        c.set_id = kSet;
        c.capsule.radius = 0.34f;
        c.capsule.half_height = 0.88f;
        c.flags = AGES_MOVE_CHAR_HANDLE_JUMP | AGES_MOVE_CHAR_HANDLE_STANCE;
        c.position = toy_to(toy_point(&t, right, up + 0.9, forward));
        return c;
    }
    ages_move_character add(double right, double up, double forward)
    {
        ages_move_character_desc c = character_desc(toy, right, up, forward);
        c.user = characters.size() + 1;
        ages_move_character h = {0};
        CHECK(api()->character_create(ctx, world, &c, &h) == AGES_OK);
        characters.push_back(h);
        return h;
    }
    // The playground's usual cast: one per feature plus a colliding pair.
    void populate()
    {
        static const double lanes[][3] = {{-15, 2, 0}, {-12, 2, 0}, {-9, 2, 0}, {-6, 2, 0}, {-3, 2, 0}, {0, 2, 0},
                                          {3, 2, 0},   {6, 5, 1},   {9, 3, 0},  {12, 6, 0}, {-18, 2, 0}, {-18, 8, 0}};
        for (const auto& l : lanes) add(l[0], l[2], l[1]);
    }

    // Scripted input for tick t: walk forward, with a few jumps and turns.
    void drive(int64_t t)
    {
        for (size_t i = 0; i < characters.size(); ++i) {
            ages_move_input_write w = {};
            w.character = characters[i];
            w.tick = AGES_MOVE_NO_TICK;
            w.input.move_input_type = AGES_MOVE_INPUT_DIRECTIONAL;
            float forward = (i == 0 && (t / 90) % 2) ? -1.0f : 1.0f;
            if (i == 11) forward = -1.0f;
            if (i == 9) forward = 0.0f;
            const ages_vec3 f = test::host()->space->forward;
            w.input.move_input = ages_vec3{f.x * forward, f.y * forward, f.z * forward};
            if ((t + int64_t(i) * 7) % 70 == 40)
                w.input.flags = AGES_MOVE_INPUT_JUMP_PRESSED | AGES_MOVE_INPUT_JUMP_JUST_PRESSED;
            CHECK(api()->inputs_write(ctx, &w, 1) == AGES_OK);
        }
    }
    void move_platform(int64_t t)
    {
        const int phase = int(t % 240);
        toy.boxes[platform].center = toy_point(&toy, 12, 2.0 * (phase < 120 ? phase : 240 - phase) / 120.0 - 0.2, 6);
        ages_move_body_pose p = {};
        p.body = kPlatform;
        p.rotation.w = 1.0f;
        p.position = toy_to(toy.boxes[platform].center);
        CHECK(api()->bodies_write(ctx, world, AGES_MOVE_NO_TICK, &p, 1) == AGES_OK);
    }

    uint32_t begin_tick(uint32_t flags = 0)
    {
        uint32_t n = 0;
        CHECK(api()->tick_begin(ctx, world, tick_number, flags, &n) == AGES_OK);
        return n;
    }
    // Up to max_query_rounds rounds. Returns the number of host batches.
    uint32_t rounds(uint32_t count)
    {
        uint32_t batches = 0;
        queries.resize(size_t(count) * AGES_MOVE_MAX_QUERIES_PER_ROUND + 1);
        results.resize(queries.size());
        const uint32_t split = options.split ? options.split : 1;
        for (uint32_t round = 0; round < AGES_MOVE_MAX_QUERY_ROUNDS; ++round) {
            uint32_t total = 0;
            for (uint32_t begin = 0; begin < count; begin += split) {
                const uint32_t end = std::min(count, begin + split);
                const ages_view v = {queries.data() + total, queries.size() - total, sizeof(ages_move_query), 0};
                const ages_move_step_packet p = {world, round, 0, &v};
                uint32_t n = 0;
                CHECK(api()->step_range(ctx, &p, begin, end, &n) == AGES_OK);
                total += n;
            }
            if (!total) break;
            ++batches;
            stats.queries += total;
            for (uint32_t i = 0; i < total; ++i) toy_query(&toy, &queries[i], &results[i]);
            const ages_cview qs = {queries.data(), total, sizeof(ages_move_query), 0};
            const ages_cview rs = {results.data(), total, sizeof(ages_move_query_result), 0};
            const ages_move_resolve_packet p = {world, &qs, &rs};
            // Two halves in reverse order, as jobs might finish.
            CHECK(api()->resolve_range(ctx, &p, total / 2, total) == AGES_OK);
            CHECK(api()->resolve_range(ctx, &p, 0, total / 2) == AGES_OK);
        }
        return batches;
    }
    void end_tick(uint32_t count)
    {
        events.assign(size_t(count) * AGES_MOVE_MAX_EVENTS_PER_TICK + 1, ages_move_event{});
        const ages_view v = {events.data(), events.size(), sizeof(ages_move_event), 0};
        uint32_t n = 0;
        CHECK(api()->tick_end(ctx, world, &v, &n) == AGES_OK);
        events.resize(n);
        for (const ages_move_event& e : events)
            if (e.kind == AGES_MOVE_EVENT_QUERY_BUDGET) ++stats.budget;
        ++tick_number;
    }
    void run_tick(uint32_t flags = 0)
    {
        const uint32_t n = begin_tick(flags);
        stats.batches.push_back(rounds(n));
        end_tick(n);
    }
    // One scripted tick: platform, inputs, tick.
    void step()
    {
        move_platform(tick_number);
        drive(tick_number);
        run_tick();
    }

    std::vector<ages_move_sync_state> states()
    {
        std::vector<ages_move_sync_state> s(characters.size());
        const ages_view v = {s.data(), s.size(), sizeof(ages_move_sync_state), 0};
        CHECK(api()->sync_states(ctx, world, &v) == AGES_OK);
        return s;
    }
    Bytes save() { return test::save_state(desc(), ctx); }
};

inline bool same_states(const std::vector<ages_move_sync_state>& a, const std::vector<ages_move_sync_state>& b)
{
    return a.size() == b.size() && (a.empty() || memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0);
}

// One chunk of a state blob (header and payload), empty if absent.
inline Bytes chunk_of(const Bytes& blob, uint32_t tag)
{
    size_t at = sizeof(ages_state_header);
    while (at + sizeof(ages_state_chunk) <= blob.size()) {
        ages_state_chunk c;
        memcpy(&c, blob.data() + at, sizeof(c));
        const size_t size = sizeof(c) + ((size_t(c.size) + 7) & ~size_t(7));
        if (c.tag == tag) return Bytes(blob.begin() + at, blob.begin() + at + size);
        at += size;
    }
    return Bytes();
}

}  // namespace rig
