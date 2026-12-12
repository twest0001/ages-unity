// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_session.hpp - shared by the recorder tests (AGES own code, MIT): a deterministic
// random world recorded through the public API, a shadow copy of it, and a decoder that
// checks a written file against the shadow at every frame and keyframe.
#ifndef AGES_REPLAY_SESSION_HPP
#define AGES_REPLAY_SESSION_HPP

#include "replay_codec.hpp"
#include "replay_frame.hpp"
#include "test_host.h"

#include <stddef.h>
#if !defined(_WIN32)
#  include <pthread.h>
#endif

AGES_EXTERN_C AGES_EXPORT const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace rt {

using namespace ages::replay;

static const uint32_t kMaxObjects = 12000;
static const uint32_t kVarMax = 300;
static const uint32_t kBytes = 64;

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
    uint64_t next() {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return s;
    }
    uint32_t below(uint32_t n) { return (uint32_t)(next() % n); }
};

inline uint64_t fnv(const void* p, size_t n, uint64_t h = 0xcbf29ce484222325ull) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

inline uint64_t object_hash(uint64_t key, uint64_t parent, uint32_t cls, uint32_t owner, const void* tr,
                            const void* bytes, const void* var, uint32_t var_len) {
    uint64_t h = fnv(&key, 8);
    h = fnv(&parent, 8, h);
    h = fnv(&cls, 4, h);
    h = fnv(&owner, 4, h);
    h = fnv(tr, sizeof(ages_transform), h);
    h = fnv(bytes, kBytes, h);
    h = fnv(&var_len, 4, h);
    return fnv(var, var_len, h);
}

inline uint64_t event_hash(uint64_t key, uint32_t name_id, uint32_t flags, const void* data, uint32_t size) {
    uint64_t h = fnv(&key, 8);
    h = fnv(&name_id, 4, h);
    h = fnv(&flags, 4, h);
    h = fnv(&size, 4, h);
    return fnv(data, size, h);
}

struct Object {
    uint64_t key, parent;
    uint32_t cls, owner, slot, var_len;
    ages_transform tr;
    uint8_t bytes[kBytes];
    uint8_t var[kVarMax];
};

struct Config {
    uint32_t objects = 200;
    uint32_t storage = AGES_REPLAY_STORAGE_FILE_OPS;
    uint32_t flags = AGES_REPLAY_RECF_DELTA_KEYFRAMES;
    double keyframe_interval_s = 2.0;
    double ring_seconds = 0;
    uint32_t full_every = 4;
    uint32_t churn_permille = 50;    // of the objects, per second
    uint64_t seed = 1;
    uint32_t encode_mode = 0;        // 0 inline, 1 one range, 2 per block, 3 random splits,
                                     // 4 one thread per block, 5 eight equal ranges
    uint32_t split_seed = 7;
    bool extras = true;              // events, markers, a second class, segments
};

struct Frame {
    uint64_t time_us, state, events;
};

// Growable array for the tests (the library's, on the test host).
template <class T> struct Vec {
    Array<T> a;
    Vec() { a.b.host = test_host(); }
    ~Vec() { a.release(); }
    uint32_t size() const { return a.count(); }
    T& operator[](uint32_t i) const { return a[i]; }
    void push(const T& v) { T_CHECK(a.push(v)); }
    void clear() { a.b.clear(); }
};

struct Bytes {
    Buf b;
    Bytes() { b.host = test_host(); }
    ~Bytes() { b.release(); }
};

inline ages_result AGES_CALL bytes_write(void* user, const void* data, uint64_t size) {
    return static_cast<Buf*>(user)->append(data, size) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

#if !defined(_WIN32)
// One encode_range call per thread: the ranges are disjoint, as the API requires.
struct EncodeThread {
    Lib* lib;
    ages_replay_recorder rec;
    uint32_t job;
    ages_result result;
    pthread_t thread;
    static void* run(void* p) {
        EncodeThread& t = *static_cast<EncodeThread*>(p);
        t.result = t.lib->api->encode_range(t.lib->ctx, t.rec, t.job, t.job + 1, 0);
        return nullptr;
    }
};
#endif

struct Session {
    Lib& lib;
    Config cfg;
    ages_replay_recorder rec = {};
    Rng rng;
    Vec<Object> objs;                // live objects
    Vec<Frame> frames;
    Bytes file;                      // ops applied in order
    Bytes op_log;                    // kind, offset, size, data of every drained op
    uint64_t next_key = 1;
    uint32_t classes = 0;
    uint32_t frame = 0;
    uint64_t record_ns = 0;          // time in end_frame + encode_range + commit_frame
    uint64_t slowest_range_ns = 0;

    Session(Lib& l, const Config& c) : lib(l), cfg(c), rng(c.seed) {}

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
        d.max_objects = kMaxObjects;
        d.created_unix_ms = 1234;
        d.friendly_name = "session";
        d.game_version = "1.0";
        const ages_replay_kv kv = { "map", "test" };
        d.metadata = &kv;
        d.metadata_count = 1;
        T_CHECK_OK(lib.api->create_recorder(lib.ctx, &d, &rec));
        register_class(0);
    }

    void register_class(uint32_t which) {
        const ages_replay_channel_desc ch[3] = {
            { ages_name_id("tr"), AGES_REPLAY_CHANNEL_TRANSFORM, 48, AGES_REPLAY_INTERP_TRANSFORM, 0, 0 },
            { ages_name_id("data"), AGES_REPLAY_CHANNEL_BYTES, kBytes, AGES_REPLAY_INTERP_STEP, 0, 0 },
            { ages_name_id("text"), AGES_REPLAY_CHANNEL_VARBYTES, kVarMax, AGES_REPLAY_INTERP_STEP, 0, 0 } };
        const ages_replay_class_desc d = { sizeof d, 1, 100u + which, which ? "second" : "first", ch, 3, 0 };
        uint32_t index = 99;
        T_CHECK_OK(lib.api->register_class(lib.ctx, rec, &d, &index));
        T_CHECK(index == which);
        if (index >= classes) classes = index + 1;
    }

    void spawn(uint32_t n) {
        Vec<ages_replay_spawn> items;
        Vec<uint32_t> slots;
        for (uint32_t i = 0; i < n; ++i) {
            const ages_replay_spawn s = { next_key++, rng.below(4) ? 0u : 1u, rng.below(classes), rng.below(8) };
            items.push(s);
            slots.push(0);
        }
        T_CHECK_OK(lib.api->spawn(lib.ctx, rec, items.a.data(), n, slots.a.data()));
        for (uint32_t i = 0; i < n; ++i) {
            Object o = {};
            o.key = items[i].key;
            o.parent = items[i].parent_key;
            o.cls = items[i].class_index;
            o.owner = items[i].owner;
            o.slot = slots[i];
            objs.push(o);
        }
    }

    void remove(uint32_t index) {
        objs[index] = objs[objs.size() - 1];
        objs.a.b.size -= sizeof(Object);
    }

    void event(uint64_t key, uint64_t* sum) {
        uint8_t data[24];
        const uint32_t size = rng.below(sizeof data);
        for (uint32_t i = 0; i < size; ++i) data[i] = (uint8_t)rng.next();
        const ages_replay_event e = { key, data, 500 + rng.below(4), size,
                                      rng.below(2) ? AGES_REPLAY_EVENTF_KEEP_ON_SEEK : 0u, 0 };
        T_CHECK_OK(lib.api->add_events(lib.ctx, rec, &e, 1));
        *sum += event_hash(key, e.name_id, e.flags, data, size);
    }

    // Writes one channel of one class for the objects chosen in `pick`.
    void write(uint32_t cls, uint32_t channel, const Vec<uint32_t>& pick, bool teleport) {
        Vec<uint32_t> slots, sizes;
        Bytes values;
        const uint32_t stride = channel == 0 ? 48u : channel == 1 ? kBytes : kVarMax;
        for (uint32_t i = 0; i < pick.size(); ++i) {
            const Object& o = objs[pick[i]];
            if (o.cls != cls) continue;
            slots.push(o.slot);
            sizes.push(o.var_len);
            const uint64_t at = values.b.size;
            T_CHECK(values.b.resize(at + stride));
            if (channel == 0) {
                memcpy(values.b.data + at, &o.tr, 48);
                values.b.data[at + 28] = 0xAB; // padding the library must not record
                values.b.data[at + 47] = 0xCD;
            } else if (channel == 1) {
                memcpy(values.b.data + at, o.bytes, kBytes);
            } else {
                memcpy(values.b.data + at, o.var, o.var_len);
            }
        }
        if (!slots.size()) return;
        ages_replay_channel_write w = {};
        w.slots = slots.a.data();
        w.sizes = channel == 2 ? sizes.a.data() : nullptr;
        w.values.data = values.b.data;
        w.values.count = slots.size();
        w.values.stride = stride;
        w.class_index = cls;
        w.channel_index = channel;
        w.flags = teleport ? AGES_REPLAY_WRITEF_TELEPORT : 0u;
        T_CHECK_OK(lib.api->write_channel(lib.ctx, rec, &w));
    }

    void encode_and_commit() {
        const uint64_t t0 = test_host()->time_ns(test_host()->user);
        uint32_t jobs = 0;
        if (cfg.encode_mode == 0) {
            T_CHECK_OK(lib.api->end_frame(lib.ctx, rec, AGES_REPLAY_ENDF_INLINE, &jobs));
            T_CHECK(jobs == 0);
            record_ns += test_host()->time_ns(test_host()->user) - t0;
            return;
        }
        T_CHECK_OK(lib.api->end_frame(lib.ctx, rec, 0, &jobs));
#if !defined(_WIN32)
        if (cfg.encode_mode == 4) {
            EncodeThread th[64];
            T_CHECK(jobs <= 64);
            for (uint32_t j = 0; j < jobs && j < 64; ++j) {
                th[j] = { &lib, rec, j, AGES_ERR_INTERNAL, pthread_t() };
                T_CHECK(pthread_create(&th[j].thread, nullptr, EncodeThread::run, &th[j]) == 0);
            }
            for (uint32_t j = 0; j < jobs && j < 64; ++j) {
                pthread_join(th[j].thread, nullptr);
                T_CHECK_OK(th[j].result);
            }
            T_CHECK_OK(lib.api->commit_frame(lib.ctx, rec));
            record_ns += test_host()->time_ns(test_host()->user) - t0;
            return;
        }
#endif
        Rng split(cfg.split_seed * 1000003ull + frame);
        const uint32_t workers = test_host()->worker_count(test_host()->user);
        // Cut [0, jobs) into ranges, then run them in a shuffled order.
        Vec<uint32_t> cuts;
        cuts.push(0);
        for (uint32_t j = 1; j < jobs; ++j)
            if (cfg.encode_mode == 2 || (cfg.encode_mode == 3 && !split.below(3)) ||
                (cfg.encode_mode == 5 && j % ((jobs + 7) / 8) == 0))
                cuts.push(j);
        cuts.push(jobs);
        Vec<uint32_t> order;
        for (uint32_t i = 0; i + 1 < cuts.size(); ++i) order.push(i);
        for (uint32_t i = order.size(); i > 1; --i) {
            const uint32_t k = split.below(i), t = order[i - 1];
            order[i - 1] = order[k];
            order[k] = t;
        }
        for (uint32_t i = 0; i < order.size(); ++i) {
            const uint32_t k = order[i];
            const uint64_t a = test_host()->time_ns(test_host()->user);
            T_CHECK_OK(lib.api->encode_range(lib.ctx, rec, cuts[k], cuts[k + 1], split.below(workers)));
            const uint64_t spent = test_host()->time_ns(test_host()->user) - a;
            if (frame > 30 && spent > slowest_range_ns) slowest_range_ns = spent;
        }
        T_CHECK_OK(lib.api->commit_frame(lib.ctx, rec));
        record_ns += test_host()->time_ns(test_host()->user) - t0;
    }

    void drain() {
        uint32_t n = 0;
        const ages_result rc = lib.api->drain_ops(lib.ctx, rec, nullptr, 0, &n);
        if (!n) { T_CHECK_OK(rc); return; }
        T_CHECK(rc == AGES_ERR_BUFFER_TOO_SMALL);
        Vec<ages_replay_write_op> ops;
        for (uint32_t i = 0; i < n; ++i) ops.push(ages_replay_write_op());
        T_CHECK_OK(lib.api->drain_ops(lib.ctx, rec, ops.a.data(), n, &n));
        for (uint32_t i = 0; i < n; ++i) {
            const ages_replay_write_op& op = ops[i];
            T_CHECK(op.kind == AGES_REPLAY_OP_APPEND ? op.offset == file.b.size : op.offset + op.size <= file.b.size);
            if (op.offset + op.size > file.b.size) T_CHECK(file.b.resize(op.offset + op.size));
            memcpy(file.b.data + op.offset, op.data, (size_t)op.size);
            op_log.b.append(&op.kind, 4);
            op_log.b.append(&op.offset, 8);
            op_log.b.append(&op.size, 8);
            op_log.b.append(op.data, op.size);
        }
    }

    // One frame at 30 Hz.
    void step() {
        const uint32_t f = frame;
        const double t = f / 30.0;
        uint64_t events = 0;
        if (cfg.extras && f == 450 && classes == 1) register_class(1); // between frames
        T_CHECK_OK(lib.api->begin_frame(lib.ctx, rec, t, f));
        if (f == 0) spawn(cfg.objects);
        if (cfg.extras && f && f % 1800 == 0) T_CHECK_OK(lib.api->begin_segment(lib.ctx, rec, "round two"));

        // Churn.
        const uint64_t expect = (uint64_t)cfg.objects * cfg.churn_permille; // per 1000, per second
        uint32_t gone = (uint32_t)(expect / 30000) + (rng.below(30000) < expect % 30000 ? 1u : 0u);
        if (f && gone && objs.size() > gone) {
            for (uint32_t i = 0; i < gone; ++i) {
                const uint32_t victim = rng.below(objs.size());
                const uint64_t key = objs[victim].key;
                const bool before = cfg.extras && rng.below(3) == 0, after = cfg.extras && rng.below(3) == 0;
                if (before) event(key, &events);
                T_CHECK_OK(lib.api->despawn(lib.ctx, rec, &key, 1));
                if (after) event(key, &events); // a "death" event after the despawn
                remove(victim);
            }
            spawn(gone);
        }
        if (cfg.extras && f % 97 == 13) { // short-lived objects: spawned and gone in one frame
            spawn(2);
            const uint64_t key = objs[objs.size() - 1].key;
            event(key, &events);
            T_CHECK_OK(lib.api->despawn(lib.ctx, rec, &key, 1));
            remove(objs.size() - 1);
        }

        // Move most objects; touch the other channels now and then.
        Vec<uint32_t> moved, data, text, still;
        for (uint32_t i = 0; i < objs.size(); ++i) {
            Object& o = objs[i];
            const bool fresh = o.tr.rot.w == 0;
            if (fresh) {
                o.tr.rot.w = 1;
                o.tr.scale.x = o.tr.scale.y = o.tr.scale.z = 1;
                o.tr.pos.x = (float)rng.below(1000);
                o.tr.pos.z = (float)rng.below(1000);
            }
            if (fresh || rng.below(10)) {
                o.tr.pos.x += (float)((int)rng.below(21) - 10) / 64.0f;
                o.tr.pos.z += (float)((int)rng.below(21) - 10) / 64.0f;
                moved.push(i);
            } else {
                still.push(i);
            }
            if ((fresh && rng.below(2)) || rng.below(100) < 3) {
                for (uint32_t k = 0, n = 1 + rng.below(6); k < n; ++k) o.bytes[rng.below(kBytes)] = (uint8_t)rng.next();
                data.push(i);
            }
            if ((fresh && rng.below(2)) || rng.below(100) < 2) {
                const uint32_t len = rng.below(kVarMax + 1);
                for (uint32_t k = o.var_len; k < len; ++k) o.var[k] = (uint8_t)('a' + rng.below(26));
                if (len) o.var[rng.below(len)] = (uint8_t)rng.next();
                memset(o.var + len, 0, kVarMax - len);
                o.var_len = len;
                text.push(i);
            }
        }
        for (uint32_t c = 0; c < classes; ++c) {
            write(c, 0, moved, f % 200 == 5);
            write(c, 0, still, false); // unchanged values cost nothing
            write(c, 1, data, false);
            write(c, 2, text, false);
        }
        if (cfg.extras) {
            if (f % 7 == 0) event(0, &events);
            if (f % 5 == 0 && objs.size()) event(objs[rng.below(objs.size())].key, &events);
        }
        encode_and_commit();
        if (cfg.extras && f % 150 == 3) {
            ages_replay_marker_desc m = {};
            m.size = sizeof m;
            m.version = AGES_REPLAY_MARKER_DESC_VERSION;
            m.name = f % 300 == 3 ? "round" : "kill"; // later ones replace earlier ones
            m.group = "test";
            m.data = &f;
            m.data_size = 4;
            m.time_start_s = -1;
            m.time_end_s = -1;
            T_CHECK_OK(lib.api->set_marker(lib.ctx, rec, &m));
        }

        Frame rec_frame = { (uint64_t)(t * 1e6 + 0.5), 0, events };
        for (uint32_t i = 0; i < objs.size(); ++i) {
            const Object& o = objs[i];
            rec_frame.state += object_hash(o.key, o.parent, o.cls, o.owner, &o.tr, o.bytes, o.var, o.var_len);
        }
        frames.push(rec_frame);
        ++frame;
    }

    void finish() {
        T_CHECK_OK(lib.api->finalize(lib.ctx, rec));
        if (cfg.storage == AGES_REPLAY_STORAGE_FILE_OPS) drain();
    }
};

// ---- decoding -----------------------------------------------------------------

inline uint64_t image_hash(const Image& img) {
    uint64_t sum = 0;
    static const uint8_t zero[kBytes] = { 0 };
    for (uint32_t i = 0; i < img.slots.count(); ++i) {
        if (!img.is_live(i)) continue;
        const Slot& s = img.slots[i];
        Image& m = const_cast<Image&>(img);
        uint32_t len = 0;
        const uint8_t* var = img.get_var(i, 2, &len);
        (void)zero;
        sum += object_hash(s.key, s.parent_key, s.class_index, s.owner, m.value(i, 0), m.value(i, 1), var, len);
    }
    return sum;
}

struct EventSum final : ApplySink {
    const Image* img;
    uint64_t sum = 0;
    explicit EventSum(const Image* i) : img(i) {}
    void on_spawn(uint32_t, const ages_replay_spawn&) override {}
    void on_despawn(uint32_t, uint64_t) override {}
    void on_state(uint32_t, uint32_t, bool) override {}
    void on_segment(uint32_t, const char*, uint32_t) override {}
    void on_event(uint32_t oid_plus1, uint32_t name_id, uint32_t flags, const uint8_t* data, uint32_t size) override {
        sum += event_hash(oid_plus1 ? img->slots[oid_plus1 - 1].key : 0, name_id, flags, data, size);
    }
};

struct Decoded {
    uint32_t frames = 0, keyframes = 0, full = 0, markers = 0, data_chunks = 0, longest_chain = 0;
    uint64_t first_us = 0, last_us = 0, mem_bytes = 0;
    bool ok = true;
};

#define RT_REQUIRE(c)          \
    do {                       \
        if (!(c)) {            \
            T_CHECK(c);        \
            out.ok = false;    \
            goto done;         \
        }                      \
    } while (0)

// The shadow frame at time t (frames are at 30 Hz from 0).
inline const Frame* frame_at(const Vec<Frame>& frames, uint64_t t_us) {
    const uint64_t i = (t_us * 30 + 500000) / 1000000;
    return i < frames.size() && frames[(uint32_t)i].time_us == t_us ? &frames[(uint32_t)i] : nullptr;
}

// Walks a file in order: DATA frames drive one image, keyframes (a FULL one and the deltas
// after it) a second one. Both must equal the shadow.
inline Decoded decode(const uint8_t* file, uint64_t size, const Vec<Frame>& frames) {
    Decoded out;
    Image stream, keys;
    Buf plain;
    plain.host = test_host();
    uint32_t chain = 0;
    bool started = false;
    ages_replay_file_summary sum;
    uint64_t at = sizeof sum;
    EventSum events(&stream);
    T_CHECK_OK(stream.init(test_host(), kMaxObjects, 0));
    T_CHECK_OK(keys.init(test_host(), kMaxObjects, 0));
    RT_REQUIRE(size >= sizeof sum);
    memcpy(&sum, file, sizeof sum);
    RT_REQUIRE(sum.magic == AGES_REPLAY_FILE_MAGIC && sum.crc32 == crc32(&sum, 200));
    while (at + sizeof(ages_replay_chunk_header) <= size) {
        ages_replay_chunk_header h;
        memcpy(&h, file + at, sizeof h);
        const uint8_t* disk = file + at + sizeof h;
        RT_REQUIRE(at + sizeof h + h.disk_size <= size);
        at += (sizeof h + h.disk_size + 7) & ~7ull;
        if (h.type == AGES_REPLAY_CHUNK_VOID) continue;
        RT_REQUIRE(h.crc32 == crc32(disk, h.disk_size));
        if (h.type == AGES_REPLAY_CHUNK_MARK) ++out.markers;
        if (h.type != AGES_REPLAY_CHUNK_DATA && h.type != AGES_REPLAY_CHUNK_KEYF) continue;

        const uint8_t* payload = disk;
        uint64_t payload_size = h.disk_size;
        if (h.flags & AGES_REPLAY_CHUNKF_ZSTD) {
            const uint32_t raw = h.type == AGES_REPLAY_CHUNK_KEYF ? (uint32_t)sizeof(ages_replay_keyframe_prefix) : 0;
            Buf body;
            body.host = test_host();
            const ages_result rc = zdecompress(test_host(), disk + raw, h.disk_size - raw, h.mem_size - raw, body);
            plain.clear();
            plain.append(disk, raw);
            plain.append(body.data, body.size);
            body.release();
            RT_REQUIRE(rc == AGES_OK);
            payload = plain.data;
            payload_size = plain.size;
        }
        out.mem_bytes += payload_size;

        if (h.type == AGES_REPLAY_CHUNK_KEYF) {
            ages_replay_keyframe_prefix p;
            RT_REQUIRE(apply_keyframe(keys, payload, payload_size, &p, nullptr) == AGES_OK);
            const Frame* f = frame_at(frames, p.time_us);
            RT_REQUIRE(f && image_hash(keys) == f->state);
            if (p.kind == AGES_REPLAY_KEYF_FULL) {
                chain = 0;
                ++out.full;
            }
            if (++chain > out.longest_chain) out.longest_chain = chain;
            ++out.keyframes;
            if (!started) { // a snapshot starts at a keyframe
                RT_REQUIRE(apply_keyframe(stream, payload, payload_size, nullptr, nullptr) == AGES_OK);
                out.first_us = out.last_us = p.time_us;
                started = true;
            }
            continue;
        }

        FrameIterator it(payload, payload_size, h.time_start_us, h.time_end_us);
        FrameHeaderView fv;
        ages_result rc;
        RT_REQUIRE(h.time_start_us >= out.last_us);
        ++out.data_chunks;
        while ((rc = it.next(&fv)) == AGES_OK) {
            RecordIterator records(fv);
            RecordView rv;
            ages_result r2;
            events.sum = 0;
            while ((r2 = records.next(&rv)) == AGES_OK) RT_REQUIRE(apply_record(stream, rv, &events) == AGES_OK);
            RT_REQUIRE(r2 == AGES_ERR_NOT_FOUND);
            const Frame* f = frame_at(frames, fv.h.time_us);
            RT_REQUIRE(f && image_hash(stream) == f->state);
            RT_REQUIRE(events.sum == f->events);
            if (!started) out.first_us = fv.h.time_us;
            started = true;
            out.last_us = fv.h.time_us;
            ++out.frames;
        }
        RT_REQUIRE(rc == AGES_ERR_NOT_FOUND);
    }
done:
    stream.release();
    keys.release();
    plain.release();
    return out;
}

} // namespace rt

#endif
