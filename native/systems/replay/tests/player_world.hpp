// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// player_world.hpp - shared by the player tests (AGES own code, MIT): a deterministic world
// recorded through the public API, a shadow log of every recorded frame, and a checker that
// compares a player's objects, changes and events against that log.
#ifndef AGES_REPLAY_PLAYER_WORLD_HPP
#define AGES_REPLAY_PLAYER_WORLD_HPP

#include "ages/ages_replay.h"
#include "test_host.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <vector>

AGES_EXTERN_C AGES_EXPORT const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace pw {

// Reports a failure once and leaves the function; c is evaluated once.
#define PW_REQUIRE(c)                                                       \
    do {                                                                    \
        if (!(c)) {                                                         \
            fprintf(stderr, "AGES-FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++t_failures;                                                   \
            return false;                                                   \
        }                                                                   \
    } while (0)

struct Lib {
    const ages_plugin_desc* desc = nullptr;
    const ages_replay_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    void open() {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        api = static_cast<const ages_replay_api*>(desc->api);
        T_CHECK_OK(desc->init(test_host(), &ctx));
    }
    void close() {
        if (ctx) desc->shutdown(ctx);
        ctx = nullptr;
    }
};

struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed * 0x9e3779b97f4a7c15ull + 1) {}
    uint32_t next() {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return (uint32_t)(s >> 16);
    }
    uint32_t below(uint32_t n) { return next() % n; }
};

inline uint64_t fnv(const void* p, size_t n, uint64_t h = 0xcbf29ce484222325ull) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

static const uint32_t kData = 16, kTextMax = 64;
// Channels: class 0 = tr, data, hp, text; class 1 = tr, data.
static const uint32_t kChTr = 0, kChData = 1, kChHp = 2, kChText = 3;
inline uint32_t channels_of(uint32_t cls) { return cls == 0 ? 4u : 2u; }

struct Obj {
    uint64_t key, parent;
    uint32_t cls, owner, slot;
    float yaw;
    ages_transform tr;
    uint8_t data[kData];
    float hp[2];
    uint8_t text[kTextMax];
    uint32_t text_len;
};

// One object of one recorded frame.
struct Rec {
    uint64_t key, parent, h_data, h_text;
    uint32_t cls, owner, text_len, teleport;
    float tr[10]; // pos xyz, rot xyzw, scale xyz
    float hp[2];
};

struct Ev {
    uint64_t key;
    uint32_t frame, name_id, keep;
};

inline void floats_of(const ages_transform& t, float out[10]) {
    const float v[10] = { t.pos.x, t.pos.y, t.pos.z, t.rot.x, t.rot.y, t.rot.z, t.rot.w,
                          t.scale.x, t.scale.y, t.scale.z };
    memcpy(out, v, sizeof v);
}

inline uint32_t diff_mask(const Rec& a, const Rec& b) {
    uint32_t m = 0;
    if (memcmp(a.tr, b.tr, sizeof a.tr)) m |= 1u << kChTr;
    if (a.h_data != b.h_data) m |= 1u << kChData;
    if (a.cls == 0 && memcmp(a.hp, b.hp, sizeof a.hp)) m |= 1u << kChHp;
    if (a.cls == 0 && (a.h_text != b.h_text || a.text_len != b.text_len)) m |= 1u << kChText;
    return m;
}

struct Config {
    uint32_t objects = 200;
    uint32_t frames = 3600; // at 30 Hz
    uint32_t storage = AGES_REPLAY_STORAGE_FILE_OPS;
    uint32_t flags = AGES_REPLAY_RECF_DELTA_KEYFRAMES;
    double keyframe_interval_s = 2.0;
    double ring_seconds = 0;
    uint32_t full_every = 4;
    uint32_t churn_permille = 50; // of the objects, per second
    uint64_t seed = 1;
    bool shadow = true;           // keep the per-frame log
};

inline uint64_t frame_time_us(uint32_t f) { return (uint64_t)(f / 30.0 * 1e6 + 0.5); }
// The newest frame at or before t.
inline uint32_t frame_of(uint64_t t_us) {
    uint32_t f = (uint32_t)(t_us * 30 / 1000000);
    while (frame_time_us(f + 1) <= t_us) ++f;
    while (f && frame_time_us(f) > t_us) --f;
    return f;
}
inline uint64_t us_of(double s) { return s > 0 ? (uint64_t)(s * 1e6 + 0.5) : 0; }

struct World {
    Lib& lib;
    Config cfg;
    ages_replay_recorder rec = {};
    Rng rng;
    std::vector<Obj> objs;
    std::vector<std::vector<Rec>> shadow; // per frame, sorted by key
    std::vector<Ev> events;               // by serial number (the payload)
    std::vector<uint32_t> event_start;    // first serial of each frame
    std::vector<uint8_t> file;            // drained ops applied in order
    std::vector<uint32_t> teleported;     // object indices of the current frame
    uint64_t next_key = 1;
    uint32_t frame = 0, markers = 0;

    World(Lib& l, const Config& c) : lib(l), cfg(c), rng(c.seed) {}

    void create() {
        ages_replay_recorder_desc d = {};
        d.size = sizeof d;
        d.version = AGES_REPLAY_RECORDER_DESC_VERSION;
        d.storage = cfg.storage;
        d.flags = cfg.flags;
        d.keyframe_interval_s = cfg.keyframe_interval_s;
        d.ring_seconds = cfg.ring_seconds;
        d.full_keyframe_every = cfg.full_every;
        d.tick_rate = 30;
        d.max_objects = cfg.objects * 2 + 64;
        d.created_unix_ms = 1234;
        d.friendly_name = "world";
        d.game_version = "1.0";
        const ages_replay_kv kv = { "map", "test" };
        d.metadata = &kv;
        d.metadata_count = 1;
        T_CHECK_OK(lib.api->create_recorder(lib.ctx, &d, &rec));
        const ages_replay_channel_desc ch[4] = {
            { ages_name_id("tr"), AGES_REPLAY_CHANNEL_TRANSFORM, 48, AGES_REPLAY_INTERP_TRANSFORM, 0, 0 },
            { ages_name_id("data"), AGES_REPLAY_CHANNEL_BYTES, kData, AGES_REPLAY_INTERP_STEP, 0, 0 },
            { ages_name_id("hp"), AGES_REPLAY_CHANNEL_BYTES, 8, AGES_REPLAY_INTERP_F32, 0, 0 },
            { ages_name_id("text"), AGES_REPLAY_CHANNEL_VARBYTES, kTextMax, AGES_REPLAY_INTERP_STEP, 0, 0 } };
        for (uint32_t c = 0; c < 2; ++c) {
            const ages_replay_class_desc cd = { sizeof cd, 1, 100u + c, c ? "second" : "first", ch, channels_of(c), 0 };
            uint32_t index = 99;
            T_CHECK_OK(lib.api->register_class(lib.ctx, rec, &cd, &index));
            T_CHECK(index == c);
        }
    }

    void spawn(uint32_t n) {
        std::vector<ages_replay_spawn> items;
        std::vector<uint32_t> slots(n);
        for (uint32_t i = 0; i < n; ++i) {
            const ages_replay_spawn s = { next_key++, rng.below(4) ? 0u : 1u, rng.below(5) ? 0u : 1u, rng.below(8) };
            items.push_back(s);
        }
        T_CHECK_OK(lib.api->spawn(lib.ctx, rec, items.data(), n, slots.data()));
        for (uint32_t i = 0; i < n; ++i) {
            Obj o = {};
            o.key = items[i].key;
            o.parent = items[i].parent_key;
            o.cls = items[i].class_index;
            o.owner = items[i].owner;
            o.slot = slots[i];
            o.yaw = (float)rng.below(628) / 100.0f;
            o.tr.scale.x = o.tr.scale.y = o.tr.scale.z = 1;
            o.tr.pos.x = (float)rng.below(1000);
            o.tr.pos.z = (float)rng.below(1000);
            turn(o);
            o.data[0] = (uint8_t)(1 + rng.below(200));
            o.hp[0] = 100;
            o.text_len = rng.below(8);
            for (uint32_t k = 0; k < o.text_len; ++k) o.text[k] = (uint8_t)('a' + rng.below(26));
            objs.push_back(o);
        }
    }

    static void turn(Obj& o) {
        o.tr.rot.x = o.tr.rot.z = 0;
        o.tr.rot.y = sinf(o.yaw * 0.5f);
        o.tr.rot.w = cosf(o.yaw * 0.5f);
    }

    void event(uint64_t key) {
        const uint32_t serial = (uint32_t)events.size();
        const Ev e = { key, frame, 500 + serial % 3, (serial % 2) ? 1u : 0u };
        events.push_back(e);
        const uint32_t payload[2] = { serial, frame };
        const ages_replay_event out = { key, payload, e.name_id, sizeof payload,
                                        e.keep ? AGES_REPLAY_EVENTF_KEEP_ON_SEEK : 0u, 0 };
        T_CHECK_OK(lib.api->add_events(lib.ctx, rec, &out, 1));
    }

    void write(uint32_t cls, uint32_t channel, const std::vector<uint32_t>& pick, bool teleport) {
        std::vector<uint32_t> slots, sizes;
        std::vector<uint8_t> values;
        const uint32_t stride = channel == kChTr ? 48u : channel == kChData ? kData : channel == kChHp ? 8u : kTextMax;
        for (uint32_t i : pick) {
            const Obj& o = objs[i];
            if (o.cls != cls || channel >= channels_of(cls)) continue;
            slots.push_back(o.slot);
            sizes.push_back(o.text_len);
            const size_t at = values.size();
            values.resize(at + stride);
            const void* src = channel == kChTr ? (const void*)&o.tr : channel == kChData ? (const void*)o.data
                              : channel == kChHp ? (const void*)o.hp : (const void*)o.text;
            memcpy(values.data() + at, src, channel == kChText ? o.text_len : stride);
        }
        if (slots.empty()) return;
        ages_replay_channel_write w = {};
        w.slots = slots.data();
        w.sizes = channel == kChText ? sizes.data() : nullptr;
        w.values.data = values.data();
        w.values.count = (uint32_t)slots.size();
        w.values.stride = stride;
        w.class_index = cls;
        w.channel_index = channel;
        w.flags = teleport ? AGES_REPLAY_WRITEF_TELEPORT : 0u;
        T_CHECK_OK(lib.api->write_channel(lib.ctx, rec, &w));
    }

    void drain() {
        uint32_t n = 0;
        const ages_result rc = lib.api->drain_ops(lib.ctx, rec, nullptr, 0, &n);
        if (!n) { T_CHECK_OK(rc); return; }
        std::vector<ages_replay_write_op> ops(n);
        T_CHECK_OK(lib.api->drain_ops(lib.ctx, rec, ops.data(), n, &n));
        for (const ages_replay_write_op& op : ops) {
            if (op.offset + op.size > file.size()) file.resize((size_t)(op.offset + op.size));
            memcpy(file.data() + op.offset, op.data, (size_t)op.size);
        }
    }

    // Records one frame.
    void step() {
        const uint32_t f = frame;
        T_CHECK_OK(lib.api->begin_frame(lib.ctx, rec, f / 30.0, f));
        event_start.push_back((uint32_t)events.size());
        teleported.clear();
        if (f == 0) spawn(cfg.objects);
        if (f == cfg.frames / 2) T_CHECK_OK(lib.api->begin_segment(lib.ctx, rec, "round two"));

        const uint64_t expect = (uint64_t)cfg.objects * cfg.churn_permille; // per 1000, per second
        const uint32_t gone = (uint32_t)(expect / 30000) + (rng.below(30000) < expect % 30000 ? 1u : 0u);
        if (f && gone && objs.size() > gone) {
            for (uint32_t i = 0; i < gone; ++i) {
                const uint32_t victim = rng.below((uint32_t)objs.size());
                const uint64_t key = objs[victim].key;
                if (rng.below(3) == 0) event(key);
                T_CHECK_OK(lib.api->despawn(lib.ctx, rec, &key, 1));
                if (rng.below(3) == 0) event(key); // after the despawn
                objs[victim] = objs.back();
                objs.pop_back();
            }
            spawn(gone);
        }
        if (f % 97 == 13) { // spawned and gone in one frame
            spawn(1);
            const uint64_t key = objs.back().key;
            event(key);
            T_CHECK_OK(lib.api->despawn(lib.ctx, rec, &key, 1));
            objs.pop_back();
        }

        std::vector<uint32_t> moved, jumped, data, hp, text;
        for (uint32_t i = 0; i < objs.size(); ++i) {
            Obj& o = objs[i];
            const bool teleport = f && f % 90 == 45 && o.key % 11 == 0;
            if (teleport) {
                o.tr.pos.x += 50;
                jumped.push_back(i);
                teleported.push_back(i);
            } else if (rng.below(10)) {
                o.tr.pos.x += (float)((int)rng.below(21) - 10) / 64.0f;
                o.tr.pos.z += (float)((int)rng.below(21) - 10) / 64.0f;
                if (rng.below(4) == 0) {
                    o.yaw += (float)((int)rng.below(21) - 10) / 50.0f;
                    turn(o);
                }
                moved.push_back(i);
            } else {
                moved.push_back(i); // unchanged values cost nothing
            }
            if (rng.below(100) < 3) o.data[rng.below(kData)] = (uint8_t)rng.next();
            data.push_back(i);
            if (rng.below(100) < 3) o.hp[rng.below(2)] += 1.0f;
            hp.push_back(i);
            if (rng.below(100) < 2) {
                o.text_len = rng.below(kTextMax + 1);
                for (uint32_t k = 0; k < o.text_len; ++k) o.text[k] = (uint8_t)('a' + rng.below(26));
                memset(o.text + o.text_len, 0, kTextMax - o.text_len);
            }
            text.push_back(i);
        }
        for (uint32_t c = 0; c < 2; ++c) {
            write(c, kChTr, moved, false);
            write(c, kChTr, jumped, true);
            write(c, kChData, data, false);
            write(c, kChHp, hp, false);
            write(c, kChText, text, false);
        }
        if (f % 7 == 0) event(0);
        if (f % 5 == 0 && !objs.empty()) event(objs[rng.below((uint32_t)objs.size())].key);

        uint32_t jobs = 0;
        T_CHECK_OK(lib.api->end_frame(lib.ctx, rec, AGES_REPLAY_ENDF_INLINE, &jobs));
        if (f % 600 == 100) {
            char name[32];
            snprintf(name, sizeof name, "marker %u", markers++);
            ages_replay_marker_desc m = {};
            m.size = sizeof m;
            m.version = AGES_REPLAY_MARKER_DESC_VERSION;
            m.name = name;
            m.group = "test";
            m.data = &f;
            m.data_size = 4;
            m.time_start_s = -1;
            m.time_end_s = -1;
            T_CHECK_OK(lib.api->set_marker(lib.ctx, rec, &m));
        }

        if (cfg.shadow) {
            std::vector<Rec> snap;
            snap.reserve(objs.size());
            for (const Obj& o : objs) {
                Rec r = {};
                r.key = o.key;
                r.parent = o.parent;
                r.cls = o.cls;
                r.owner = o.owner;
                floats_of(o.tr, r.tr);
                r.h_data = fnv(o.data, kData);
                if (o.cls == 0) {
                    memcpy(r.hp, o.hp, sizeof r.hp);
                    r.text_len = o.text_len;
                    r.h_text = fnv(o.text, o.text_len);
                }
                snap.push_back(r);
            }
            for (uint32_t i : teleported) snap[i].teleport = 1;
            std::sort(snap.begin(), snap.end(), [](const Rec& a, const Rec& b) { return a.key < b.key; });
            shadow.push_back(std::move(snap));
        }
        ++frame;
    }

    void finish() {
        T_CHECK_OK(lib.api->finalize(lib.ctx, rec));
        if (cfg.storage == AGES_REPLAY_STORAGE_FILE_OPS) drain();
    }

    void record() {
        create();
        while (frame < cfg.frames) {
            step();
            if (cfg.storage == AGES_REPLAY_STORAGE_FILE_OPS) drain();
        }
        finish();
    }
};

// ---- the player side ----------------------------------------------------------

inline ages_replay_player_desc player_desc(uint32_t source) {
    ages_replay_player_desc d = {};
    d.size = sizeof d;
    d.version = AGES_REPLAY_PLAYER_DESC_VERSION;
    d.source = source;
    return d;
}

inline ages_replay_player_state player_state(Lib& lib, ages_replay_player p) {
    ages_replay_player_state s = {};
    s.size = sizeof s;
    T_CHECK_OK(lib.api->get_state(lib.ctx, p, &s));
    return s;
}

inline std::vector<ages_replay_change> changes_of(Lib& lib, ages_replay_player p) {
    uint32_t n = 0;
    lib.api->get_changes(lib.ctx, p, nullptr, 0, &n);
    std::vector<ages_replay_change> out(n);
    if (n) T_CHECK_OK(lib.api->get_changes(lib.ctx, p, out.data(), n, &n));
    return out;
}

struct Delivered {
    uint32_t serial, flags;
    uint64_t key;
};

// Events of the last call, checked against the world's log (payload, key, name, time).
inline bool events_of(Lib& lib, ages_replay_player p, const World& w, std::vector<Delivered>& out) {
    uint32_t n = 0;
    lib.api->get_events(lib.ctx, p, nullptr, 0, &n);
    out.clear();
    std::vector<ages_replay_event_out> ev(n);
    if (n) PW_REQUIRE(lib.api->get_events(lib.ctx, p, ev.data(), n, &n) == AGES_OK);
    for (const ages_replay_event_out& e : ev) {
        PW_REQUIRE(e.size == 8 && e.data);
        uint32_t payload[2];
        memcpy(payload, e.data, 8);
        PW_REQUIRE(payload[0] < w.events.size());
        const Ev& x = w.events[payload[0]];
        PW_REQUIRE(e.name_id == x.name_id && e.key == x.key && payload[1] == x.frame);
        PW_REQUIRE(us_of(e.time_s) == frame_time_us(x.frame));
        PW_REQUIRE((e.slot == 0xFFFFFFFFu) || x.key != 0);
        out.push_back(Delivered{ payload[0], e.flags, e.key });
    }
    return true;
}

// Mirrors what a host would hold: key -> slot from the change lists, checked against the log.
struct View {
    Lib& lib;
    const World& world;
    ages_replay_player player;
    struct Held { uint64_t key; uint32_t slot; };
    std::vector<Held> held; // sorted by key
    int64_t frame = -1;     // frame shown, -1 = nothing

    View(Lib& l, const World& w, ages_replay_player p) : lib(l), world(w), player(p) {}

    int64_t find(uint64_t key) const {
        auto it = std::lower_bound(held.begin(), held.end(), key, [](const Held& h, uint64_t k) { return h.key < k; });
        return it != held.end() && it->key == key ? (int64_t)(it - held.begin()) : -1;
    }

    // Every live object and channel value equals the log's frame f.
    bool image_is(uint32_t f) {
        const std::vector<Rec>& want = world.shadow[f];
        PW_REQUIRE(player_state(lib, player).live_objects == want.size());
        PW_REQUIRE(held.size() == want.size());
        std::vector<uint32_t> seen;
        for (const Rec& r : want) {
            uint32_t slot = 0;
            PW_REQUIRE(lib.api->find_slot(lib.ctx, player, r.key, &slot) == AGES_OK);
            const int64_t h = find(r.key);
            PW_REQUIRE(h >= 0 && held[(size_t)h].slot == slot);
            seen.push_back(slot);
            uint8_t v[kTextMax];
            uint32_t n = 0;
            ages_transform tr;
            PW_REQUIRE(lib.api->read_value(lib.ctx, player, slot, kChTr, &tr, sizeof tr, &n) == AGES_OK && n == 48);
            float got[10];
            floats_of(tr, got);
            PW_REQUIRE(memcmp(got, r.tr, sizeof got) == 0);
            PW_REQUIRE(lib.api->read_value(lib.ctx, player, slot, kChData, v, sizeof v, &n) == AGES_OK && n == kData);
            PW_REQUIRE(fnv(v, n) == r.h_data);
            if (r.cls != 0) continue;
            PW_REQUIRE(lib.api->read_value(lib.ctx, player, slot, kChHp, v, sizeof v, &n) == AGES_OK && n == 8);
            PW_REQUIRE(memcmp(v, r.hp, 8) == 0);
            PW_REQUIRE(lib.api->read_value(lib.ctx, player, slot, kChText, v, sizeof v, &n) == AGES_OK);
            PW_REQUIRE(n == r.text_len && fnv(v, n) == r.h_text);
        }
        std::sort(seen.begin(), seen.end());
        PW_REQUIRE(std::adjacent_find(seen.begin(), seen.end()) == seen.end());
        return true;
    }

    // Applies the change list of the last call, which showed frame f. With exact = true the
    // STATE masks equal the difference between the frames; else (after a seek) they cover it.
    bool follow(uint32_t f, bool exact) {
        const std::vector<ages_replay_change> list = changes_of(lib, player);
        static const std::vector<Rec> kNone;
        const std::vector<Rec>& before = frame < 0 ? kNone : world.shadow[(size_t)frame];
        const std::vector<Rec>& after = world.shadow[f];
        uint32_t spawns = 0, despawns = 0, states = 0, want_spawns = 0, want_despawns = 0, want_states = 0;
        size_t a = 0, b = 0;
        while (a < before.size() || b < after.size()) {
            if (b >= after.size() || (a < before.size() && before[a].key < after[b].key)) ++want_despawns, ++a;
            else if (a >= before.size() || after[b].key < before[a].key) ++want_spawns, ++b;
            else {
                if (diff_mask(before[a], after[b])) ++want_states;
                ++a;
                ++b;
            }
        }
        auto rank = [](uint32_t kind) { return kind == AGES_REPLAY_CHANGE_DESPAWN ? 0 : kind == AGES_REPLAY_CHANGE_SPAWN ? 1 : 2; };
        int last = 0;
        auto rec_of = [](const std::vector<Rec>& v, uint64_t key) -> const Rec* {
            auto it = std::lower_bound(v.begin(), v.end(), key, [](const Rec& r, uint64_t k) { return r.key < k; });
            return it != v.end() && it->key == key ? &*it : nullptr;
        };
        std::vector<uint64_t> changed;
        for (const ages_replay_change& c : list) {
            PW_REQUIRE(c.kind >= 1 && c.kind <= 3);
            PW_REQUIRE(rank(c.kind) >= last);
            last = rank(c.kind);
            const Rec* was = rec_of(before, c.key);
            const Rec* is = rec_of(after, c.key);
            if (c.kind == AGES_REPLAY_CHANGE_DESPAWN) {
                ++despawns;
                const int64_t h = find(c.key);
                PW_REQUIRE(was && !is && h >= 0 && held[(size_t)h].slot == c.slot);
                held.erase(held.begin() + h);
                continue;
            }
            PW_REQUIRE(is);
            PW_REQUIRE(c.class_index == is->cls && c.owner == is->owner && c.parent_key == is->parent);
            if (c.kind == AGES_REPLAY_CHANGE_SPAWN) {
                ++spawns;
                PW_REQUIRE(!was && find(c.key) < 0);
                const Held h = { c.key, c.slot };
                held.insert(std::lower_bound(held.begin(), held.end(), c.key,
                                             [](const Held& x, uint64_t k) { return x.key < k; }), h);
            } else {
                const int64_t h = find(c.key);
                PW_REQUIRE(was && h >= 0 && held[(size_t)h].slot == c.slot);
                const uint32_t diff = diff_mask(*was, *is);
                if (diff) ++states;
                if (exact) PW_REQUIRE(c.channel_mask == diff);
                else PW_REQUIRE((c.channel_mask & diff) == diff);
                changed.push_back(c.key);
            }
        }
        std::sort(changed.begin(), changed.end());
        PW_REQUIRE(std::adjacent_find(changed.begin(), changed.end()) == changed.end());
        PW_REQUIRE(spawns == want_spawns && despawns == want_despawns && states == want_states);
        frame = f;
        return true;
    }
};

} // namespace pw

#endif
