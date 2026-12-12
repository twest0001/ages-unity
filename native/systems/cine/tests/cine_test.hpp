// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the cine tests: a leak-counting host, checks, a small sequence
// builder and a plugin fixture that drives the library only through its table.
// Sequences use 800 ticks per second, so advance(0.125) is exactly 100 ticks.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "ages/ages_cine.h"
#include "ages/ages_plugin.h"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

inline long g_live = 0;
inline int g_failures = 0;

#define CHECK(c)                                                                                 \
    do {                                                                                         \
        if (!(c)) {                                                                              \
            if (test::g_failures < 30) printf("  %s:%d: failed: %s\n", __FILE__, __LINE__, #c);  \
            ++test::g_failures;                                                                  \
        }                                                                                        \
    } while (0)

#define CHECK_NEAR(actual_, expected_, tolerance_)                                               \
    do {                                                                                         \
        const double va = (actual_), vb = (expected_);                                           \
        if (!(fabs(va - vb) <= (tolerance_))) {                                                  \
            if (test::g_failures < 30)                                                           \
                printf("  %s:%d: failed: %s = %.9g, expected %.9g\n", __FILE__, __LINE__,        \
                       #actual_, va, vb);                                                        \
            ++test::g_failures;                                                                  \
        }                                                                                        \
    } while (0)

// Run one item and print its verdict.
template <class F>
void section(const char* name, F&& body)
{
    const int before = g_failures;
    body();
    printf("%s %s\n", g_failures == before ? "AGES-PASS" : "AGES-FAIL", name);
    fflush(stdout);
}

inline int done() { return g_failures ? 1 : 0; }

inline void* AGES_CALL mem_alloc(void*, uint64_t size, uint64_t align, uint32_t)
{
    if (align < sizeof(void*)) align = sizeof(void*);
    if (size > (1ull << 32)) return nullptr;
    unsigned char* raw = static_cast<unsigned char*>(malloc(size_t(size + align + sizeof(void*))));
    if (!raw) return nullptr;
    uintptr_t p = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
    reinterpret_cast<void**>(p)[-1] = raw;
    ++g_live;
    return reinterpret_cast<void*>(p);
}
inline void AGES_CALL mem_free(void*, void* p)
{
    if (!p) return;
    --g_live;
    free(static_cast<void**>(p)[-1]);
}
inline void AGES_CALL log_line(void*, int32_t level, const char* system, const char* msg)
{
    if (level >= AGES_LOG_ERROR) printf("  [%s] %s\n", system, msg);
}

struct Host {
    ages_space space = {};
    ages_host_api api = {};

    Host()
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        space.up = {0, 0, 1};
        space.forward = {1, 0, 0};
        space.right = {0, 1, 0};
        space.handedness = AGES_HANDED_LEFT;
        space.meters_per_unit = 0.01f;
        api.size = sizeof(api);
        api.version = AGES_HOST_API_VERSION;
        api.space = &space;
        api.mem_alloc = mem_alloc;
        api.mem_free = mem_free;
        api.log = log_line;
    }
    Host(const Host&) = delete;
};

constexpr ages_cine_rate kRate = {800, 1};
constexpr double kStep = 0.125; /* 100 ticks */

inline ages_cine_key key(int32_t tick, double value, uint32_t flags = AGES_CINE_INTERP_LINEAR)
{
    ages_cine_key k = {};
    k.tick = tick;
    k.flags = flags;
    k.value = value;
    return k;
}

template <class T>
ages_cview view_of(const std::vector<T>& v)
{
    ages_cview out = {};
    out.data = v.empty() ? nullptr : v.data();
    out.count = v.size();
    out.stride = sizeof(T);
    return out;
}

// Add sections right after their track: a track's sections are contiguous.
struct Seq {
    int32_t start = 0, end = 1000;
    std::vector<ages_cine_binding_desc> bindings;
    std::vector<ages_cine_track_desc> tracks;
    std::vector<ages_cine_section_desc> sections;
    std::vector<ages_cine_channel_desc> channels;
    std::vector<ages_cine_key> keys;
    std::vector<ages_cine_event_key> events;
    std::vector<ages_cine_clip_desc> clips;
    std::vector<ages_cine_sub_desc> subs;
    std::vector<ages_cine_override_desc> overrides;

    int32_t binding(const char* name, uint32_t flags = 0)
    {
        ages_cine_binding_desc b = {};
        b.name_id = ages_name_id(name);
        b.flags = flags;
        b.parent = -1;
        bindings.push_back(b);
        return int32_t(bindings.size()) - 1;
    }
    uint32_t channel(int32_t kind, const std::vector<ages_cine_key>& list)
    {
        ages_cine_channel_desc c = {};
        c.kind = kind;
        c.first_key = uint32_t(keys.size());
        c.key_count = uint32_t(list.size());
        keys.insert(keys.end(), list.begin(), list.end());
        channels.push_back(c);
        return uint32_t(channels.size()) - 1;
    }
    uint32_t curve(const std::vector<ages_cine_key>& list) { return channel(AGES_CINE_CHANNEL_CURVE, list); }
    uint32_t constant(double value) { return curve({key(0, value, AGES_CINE_INTERP_CONSTANT)}); }
    uint32_t event_channel(const std::vector<ages_cine_event_key>& list)
    {
        ages_cine_channel_desc c = {};
        c.kind = AGES_CINE_CHANNEL_EVENT;
        c.first_key = uint32_t(events.size());
        c.key_count = uint32_t(list.size());
        events.insert(events.end(), list.begin(), list.end());
        channels.push_back(c);
        return uint32_t(channels.size()) - 1;
    }
    void track(int32_t type, int32_t binding_index = -1, const char* property = nullptr, uint32_t flags = 0)
    {
        ages_cine_track_desc t = {};
        t.type = type;
        t.flags = flags;
        t.binding = binding_index;
        t.property_id = property ? ages_name_id(property) : 0u;
        t.first_section = uint32_t(sections.size());
        tracks.push_back(t);
    }
    // The last track gets a section over [from, to) with `count` channels from `first`.
    ages_cine_section_desc& add(int32_t from, int32_t to, uint32_t first = 0, uint32_t count = 0)
    {
        ages_cine_section_desc s = {};
        s.start_tick = from;
        s.end_tick = to;
        s.first_channel = first;
        s.channel_count = count;
        s.weight_channel = -1;
        s.payload = -1;
        s.completion = AGES_CINE_COMPLETION_KEEP;
        sections.push_back(s);
        ++tracks.back().section_count;
        return sections.back();
    }
    ages_cine_sequence_desc desc() const
    {
        ages_cine_sequence_desc d = {};
        d.size = sizeof(d);
        d.version = 1u;
        d.tick_rate = kRate;
        d.display_rate = {30, 1};
        d.start_tick = start;
        d.end_tick = end;
        d.bindings = view_of(bindings);
        d.tracks = view_of(tracks);
        d.sections = view_of(sections);
        d.channels = view_of(channels);
        d.keys = view_of(keys);
        d.event_keys = view_of(events);
        d.clips = view_of(clips);
        d.subs = view_of(subs);
        d.overrides = view_of(overrides);
        return d;
    }
};

struct Frame {
    std::vector<double> values;
    std::vector<ages_cine_sample> samples;
    std::vector<uint32_t> sample_counts, slot_flags;
};

struct Fixture {
    Host host;
    const ages_plugin_desc* desc = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    const ages_cine_api* api = nullptr;

    Fixture()
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc != nullptr);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
        api = static_cast<const ages_cine_api*>(desc->api);
    }
    ~Fixture()
    {
        if (ctx) desc->shutdown(ctx);
    }
    Fixture(const Fixture&) = delete;

    std::vector<uint8_t> cook(const Seq& seq)
    {
        const ages_cine_sequence_desc d = seq.desc();
        uint64_t size = 0;
        CHECK(api->sequence_cook(ctx, &d, nullptr, 0, &size) == AGES_ERR_BUFFER_TOO_SMALL);
        std::vector<uint8_t> blob(static_cast<size_t>(size));
        CHECK(api->sequence_cook(ctx, &d, blob.data(), blob.size(), &size) == AGES_OK);
        return blob;
    }
    static uint64_t hash_of(const std::vector<uint8_t>& blob)
    {
        ages_asset_header header = {};
        if (blob.size() >= sizeof(header)) memcpy(&header, blob.data(), sizeof(header));
        return header.content_hash;
    }
    void load(ages_asset_id id, const std::vector<uint8_t>& blob)
    {
        CHECK(api->asset_register(ctx, id, blob.data(), blob.size()) == AGES_OK);
    }
    ages_cine_asset_info info(ages_asset_id id)
    {
        ages_cine_asset_info out = {};
        out.size = sizeof(out);
        out.version = 1u;
        CHECK(api->asset_info(ctx, id, &out) == AGES_OK);
        return out;
    }
    std::vector<ages_cine_slot_desc> slots(ages_asset_id id)
    {
        std::vector<ages_cine_slot_desc> out(info(id).slot_count);
        uint32_t n = 0;
        CHECK(api->asset_slots(ctx, id, out.data(), uint32_t(out.size()), &n) == AGES_OK);
        return out;
    }
    // Index of the slot with this property, or -1.
    int slot(ages_asset_id id, const char* property)
    {
        const std::vector<ages_cine_slot_desc> list = slots(id);
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].property_id == ages_name_id(property)) return int(i);
        return -1;
    }
    ages_cine_player create(ages_asset_id id, int32_t finish = AGES_CINE_FINISH_RESTORE, uint32_t flags = 0)
    {
        ages_cine_player_desc d = {};
        d.size = sizeof(d);
        d.version = 1u;
        d.asset = id;
        d.finish = finish;
        d.flags = flags;
        ages_cine_player p = {};
        CHECK(api->player_create(ctx, &d, &p) == AGES_OK);
        return p;
    }
    void play(ages_cine_player p, float rate = 1.0f, int32_t loop_mode = AGES_CINE_LOOP_NONE, int32_t loops = -1)
    {
        ages_cine_play_params params = {};
        params.size = sizeof(params);
        params.version = 1u;
        params.rate = rate;
        params.loop_mode = loop_mode;
        params.loop_count = loops;
        CHECK(api->player_play(ctx, p, &params) == AGES_OK);
    }
    void jump(ages_cine_player p, int32_t tick, int32_t mode = AGES_CINE_SET_JUMP)
    {
        const ages_cine_time t = {tick, 0.0f};
        CHECK(api->player_set_time(ctx, p, t, mode) == AGES_OK);
    }
    // Advances every player; CAPTUREs are answered with `initial` in each component.
    std::vector<ages_cine_record> advance(double dt, double initial = 0.0)
    {
        std::vector<ages_cine_record> out(512);
        uint32_t n = 0;
        CHECK(api->advance(ctx, dt, out.data(), uint32_t(out.size()), &n) == AGES_OK);
        out.resize(n);
        for (const ages_cine_record& r : out) {
            if (r.type != AGES_CINE_RECORD_CAPTURE) continue;
            ages_cine_player_info pi = player(r.player);
            const std::vector<ages_cine_slot_desc> list = slots(pi.asset);
            const uint32_t count = list[size_t(r.slot)].component_count;
            if (!count) continue;
            const std::vector<double> values(count, initial);
            CHECK(api->player_set_initial(ctx, r.player, uint32_t(r.slot), values.data(), count) == AGES_OK);
        }
        return out;
    }
    ages_cine_player_info player(ages_cine_player p)
    {
        ages_cine_player_info out = {};
        out.size = sizeof(out);
        out.version = 1u;
        CHECK(api->player_info(ctx, p, &out) == AGES_OK);
        return out;
    }
    Frame evaluate(ages_cine_player p)
    {
        const ages_cine_asset_info a = info(player(p).asset);
        Frame f;
        f.values.assign(a.value_count + 1, 0.0);
        f.samples.assign(a.sample_count + 1, ages_cine_sample{});
        f.sample_counts.assign(a.slot_count + 1, 0u);
        f.slot_flags.assign(a.slot_count + 1, 0u);
        const uint32_t base = 0;
        ages_cine_eval_batch b = {};
        b.size = sizeof(b);
        b.version = 1u;
        b.players = &p;
        b.value_base = &base;
        b.sample_base = &base;
        b.slot_base = &base;
        b.values = f.values.data();
        b.samples = f.samples.data();
        b.sample_counts = f.sample_counts.data();
        b.slot_flags = f.slot_flags.data();
        b.count = 1;
        b.value_capacity = a.value_count;
        b.sample_capacity = a.sample_count;
        b.slot_capacity = a.slot_count;
        CHECK(api->evaluate(ctx, &b, 0, 1) == AGES_OK);
        return f;
    }
    // The first component of a value slot after evaluating the player.
    double value(ages_cine_player p, const char* property)
    {
        const ages_asset_id id = player(p).asset;
        const int s = slot(id, property);
        CHECK(s >= 0);
        if (s < 0) return 0.0;
        const Frame f = evaluate(p);
        CHECK(f.slot_flags[size_t(s)] & AGES_CINE_OUT_WRITTEN);
        return f.values[slots(id)[size_t(s)].value_offset];
    }
};

inline int count_of(const std::vector<ages_cine_record>& records, int32_t type)
{
    int n = 0;
    for (const ages_cine_record& r : records) n += r.type == type;
    return n;
}

typedef std::vector<uint8_t> Bytes;
inline ages_result AGES_CALL write_bytes(void* user, const void* data, uint64_t size)
{
    Bytes* out = static_cast<Bytes*>(user);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    out->insert(out->end(), p, p + size);
    return AGES_OK;
}
inline Bytes save_state(const ages_plugin_desc* desc, ages_plugin_ctx* ctx)
{
    Bytes out;
    const ages_writer w = {&out, write_bytes};
    CHECK(desc->state_save(ctx, &w) == AGES_OK);
    return out;
}

// splitmix64
struct Random {
    uint64_t s;
    explicit Random(uint64_t seed) : s(seed) {}
    uint64_t u64()
    {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    uint32_t below(uint32_t n) { return n ? uint32_t(u64() % n) : 0u; }
};

// A sequence with one of most things, nested once. Registers `inner_id` and `id`.
inline void load_sample(Fixture& fx, ages_asset_id inner_id, ages_asset_id id)
{
    Seq inner;
    inner.end = 400;
    const int32_t actor = inner.binding("actor");
    inner.track(AGES_CINE_TRACK_FLOAT, actor, "glow");
    inner.add(0, 400, inner.curve({key(0, 0.0, AGES_CINE_INTERP_CUBIC | AGES_CINE_TANGENT_AUTO),
                                   key(200, 4.0, AGES_CINE_INTERP_CUBIC | AGES_CINE_TANGENT_AUTO),
                                   key(399, 1.0)}),
              1);
    inner.track(AGES_CINE_TRACK_EVENT);
    inner.add(0, 400, inner.event_channel({{50, 7u, 1, 0.5f}, {350, 8u, 2, 0.25f}}), 1);
    const std::vector<uint8_t> inner_blob = fx.cook(inner);
    fx.load(inner_id, inner_blob);

    Seq outer;
    const int32_t door = outer.binding("door", AGES_CINE_BINDING_SPAWNABLE);
    outer.track(AGES_CINE_TRACK_ACTIVATION, door);
    outer.add(100, 700);
    outer.track(AGES_CINE_TRACK_FLOAT, door, "open");
    const uint32_t open = outer.curve({key(0, 0.0), key(999, 10.0)});
    ages_cine_section_desc& s = outer.add(0, 1000, open, 1);
    s.ease_in_ticks = 100;
    s.ease_in_curve = AGES_CINE_EASE_CUBIC + AGES_CINE_EASE_INOUT;
    s.completion = AGES_CINE_COMPLETION_RESTORE;
    ages_cine_sub_desc sub = {};
    sub.content_hash = Fixture::hash_of(inner_blob);
    sub.play_rate = 1.0f;
    sub.flags = AGES_CINE_SUB_LOOP;
    outer.subs.push_back(sub);
    outer.track(AGES_CINE_TRACK_SEQUENCE);
    outer.add(0, 1000).payload = 0;
    fx.load(id, fx.cook(outer));
}

} // namespace test
