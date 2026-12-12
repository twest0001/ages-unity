// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_keyframe.cpp - keyframe scheduling: delta chain length, forced full keyframes,
// requests, ring mode and snapshots (AGES own code).
#include "replay_session.hpp"

using namespace rt;

struct Key {
    uint32_t index, kind, base;
    uint64_t time_us;
};

static void keyframes_of(const Buf& file, Vec<Key>& out) {
    out.clear();
    for (uint64_t at = 256; at + 40 <= file.size;) {
        ages_replay_chunk_header h;
        memcpy(&h, file.data + at, sizeof h);
        if (h.type == AGES_REPLAY_CHUNK_KEYF) {
            ages_replay_keyframe_prefix p; // always stored uncompressed
            memcpy(&p, file.data + at + 40, sizeof p);
            out.push({ p.keyframe_index, p.kind, p.base_full_index, p.time_us });
        }
        at += (40 + h.disk_size + 7) & ~7ull;
    }
}

static void chains(uint32_t full_every, uint32_t flags) {
    Lib lib;
    lib.open();
    {
        Config c;
        c.objects = 40;
        c.keyframe_interval_s = 1.0;
        c.full_every = full_every;
        c.flags = flags;
        c.extras = false;
        c.churn_permille = 300;
        Session s(lib, c);
        s.create();
        for (uint32_t f = 0; f < 600; ++f) s.step();
        s.finish();
        Vec<Key> k;
        keyframes_of(s.file.b, k);
        T_CHECK(k.size() == 20);
        const uint32_t every = flags & AGES_REPLAY_RECF_DELTA_KEYFRAMES ? full_every : 1;
        for (uint32_t i = 0; i < k.size(); ++i) {
            T_CHECK(k[i].index == i && k[i].base == i - i % every);
            T_CHECK(k[i].kind == (i % every ? AGES_REPLAY_KEYF_DELTA : AGES_REPLAY_KEYF_FULL));
        }
        const Decoded d = decode(s.file.b.data, s.file.b.size, s.frames);
        T_CHECK(d.ok && d.frames == 600 && d.longest_chain == every);
        T_CHECK_OK(lib.api->destroy_recorder(lib.ctx, s.rec));
    }
    lib.close();
}

static void forced() {
    Lib lib;
    lib.open();
    {
        Config c;
        c.objects = 20;
        c.keyframe_interval_s = 100.0;
        c.full_every = 8;
        c.extras = false;
        Session s(lib, c);
        s.create();
        for (uint32_t f = 0; f < 120; ++f) {
            if (f == 20) T_CHECK_OK(lib.api->request_keyframe(lib.ctx, s.rec, 0)); // delta
            if (f == 40) T_CHECK_OK(lib.api->request_keyframe(lib.ctx, s.rec, 1)); // full
            if (f == 60) {
                // A segment: one frame by hand with begin_segment in it.
                T_CHECK_OK(lib.api->begin_frame(lib.ctx, s.rec, f / 30.0, f));
                T_CHECK_OK(lib.api->begin_segment(lib.ctx, s.rec, "next level"));
                uint32_t jobs = 0;
                T_CHECK_OK(lib.api->end_frame(lib.ctx, s.rec, AGES_REPLAY_ENDF_INLINE, &jobs));
                Frame fr = s.frames[s.frames.size() - 1];
                fr.time_us = (uint64_t)(f / 30.0 * 1e6 + 0.5);
                fr.events = 0;
                s.frames.push(fr);
                ++s.frame;
                continue;
            }
            s.step();
        }
        s.finish();
        Vec<Key> k;
        keyframes_of(s.file.b, k);
        T_CHECK(k.size() == 4);
        if (k.size() == 4) {
            T_CHECK(k[0].kind == AGES_REPLAY_KEYF_FULL && k[0].time_us == 0);
            T_CHECK(k[1].kind == AGES_REPLAY_KEYF_DELTA && k[1].base == 0 && k[1].time_us == 666667);
            T_CHECK(k[2].kind == AGES_REPLAY_KEYF_FULL && k[2].base == 2 && k[2].time_us == 1333333);
            T_CHECK(k[3].kind == AGES_REPLAY_KEYF_FULL && k[3].time_us == 2000000);
        }
        const Decoded d = decode(s.file.b.data, s.file.b.size, s.frames);
        T_CHECK(d.ok && d.frames == 120);
        T_CHECK_OK(lib.api->destroy_recorder(lib.ctx, s.rec));
    }
    lib.close();
}

// Ring mode keeps a window of FULL keyframes; a FILE_OPS recorder with ring_seconds keeps
// the same window beside its file. Snapshots of both decode against the shadow.
static void ring(uint32_t storage) {
    Lib lib;
    lib.open();
    {
        Config c;
        c.objects = 60;
        c.storage = storage;
        c.keyframe_interval_s = 2.0;
        c.ring_seconds = 5.0;
        c.extras = false;
        c.churn_permille = 100;
        Session s(lib, c);
        s.create();
        uint64_t mid_bytes = 0, end_bytes = 0;
        ages_replay_recorder_stats st = {};
        st.size = sizeof st;
        for (uint32_t f = 0; f < 1800; ++f) {
            s.step();
            if (storage == AGES_REPLAY_STORAGE_FILE_OPS) s.drain();
            if (f == 900 || f == 1799) {
                T_CHECK_OK(lib.api->get_recorder_stats(lib.ctx, s.rec, &st));
                (f == 900 ? mid_bytes : end_bytes) = st.memory_bytes;
            }
        }
        T_CHECK(end_bytes < mid_bytes + mid_bytes / 2); // the ring does not grow with time
        if (storage == AGES_REPLAY_STORAGE_MEMORY_RING) {
            T_CHECK(st.duration_s >= 5.0 && st.duration_s < 7.5);
            uint32_t n = 0;
            T_CHECK(lib.api->drain_ops(lib.ctx, s.rec, nullptr, 0, &n) == AGES_ERR_STATE);
        }
        // Every retained keyframe is FULL in a memory ring; with a file, deltas are kept too.
        MemoryStore* store = recorder_store(find_recorder(reinterpret_cast<Ctx*>(lib.ctx), s.rec));
        T_CHECK(store != nullptr);
        uint32_t held = 0, full = 0;
        for (uint32_t i = 0; store && i < store->chunks.count(); ++i) {
            if (store->chunks[i].type != AGES_REPLAY_CHUNK_KEYF) continue;
            const uint8_t* at = store->at(store->chunks[i].offset + 40, sizeof(ages_replay_keyframe_prefix));
            T_CHECK(at != nullptr);
            if (!at) continue;
            ages_replay_keyframe_prefix p;
            memcpy(&p, at, sizeof p);
            ++held;
            full += p.kind == AGES_REPLAY_KEYF_FULL;
        }
        T_CHECK(held >= 3 && full >= 1);
        if (storage == AGES_REPLAY_STORAGE_MEMORY_RING) T_CHECK(full == held && held <= 4);

        // A snapshot is the keyframe at or before `from` and everything after it: here, all of them.
        Bytes snap;
        const ages_writer wr = { &snap.b, bytes_write };
        T_CHECK_OK(lib.api->snapshot(lib.ctx, s.rec, 0.0, 1e9, &wr));
        Vec<Key> k;
        keyframes_of(snap.b, k);
        T_CHECK(k.size() == held && k[0].kind == AGES_REPLAY_KEYF_FULL);
        Decoded d = decode(snap.b.data, snap.b.size, s.frames);
        T_CHECK(d.ok && d.keyframes == held && d.last_us == s.frames[1799].time_us);
        T_CHECK(d.last_us - d.first_us >= 5000000);

        // The last two seconds only (a kill-cam clip).
        snap.b.clear();
        T_CHECK_OK(lib.api->snapshot(lib.ctx, s.rec, 57.0, 59.0, &wr));
        d = decode(snap.b.data, snap.b.size, s.frames);
        T_CHECK(d.ok && d.first_us <= 57000000 && d.first_us >= 54000000 && d.last_us >= 59000000);
        s.finish();
        if (storage == AGES_REPLAY_STORAGE_FILE_OPS) {
            const Decoded whole = decode(s.file.b.data, s.file.b.size, s.frames);
            T_CHECK(whole.ok && whole.frames == 1800);
        }
        T_CHECK_OK(lib.api->destroy_recorder(lib.ctx, s.rec));
    }
    lib.close();
}

int main() {
    chains(1, AGES_REPLAY_RECF_DELTA_KEYFRAMES);
    chains(3, AGES_REPLAY_RECF_DELTA_KEYFRAMES);
    chains(6, AGES_REPLAY_RECF_DELTA_KEYFRAMES);
    chains(6, 0);
    chains(6, AGES_REPLAY_RECF_DELTA_KEYFRAMES | AGES_REPLAY_RECF_NO_COMPRESSION);
    forced();
    ring(AGES_REPLAY_STORAGE_MEMORY_RING);
    ring(AGES_REPLAY_STORAGE_FILE_OPS);
    T_CHECK(test_host_live_bytes() == 0);
    return t_finish("replay_keyframe");
}
