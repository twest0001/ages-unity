// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_memory_store.cpp - rolling retention, snapshot and attached reading (AGES own code, MIT).
#include "replay_test_util.hpp"

using namespace rt;

namespace {

constexpr uint64_t kSec = 1000000, kRing = 20 * kSec;

// Every chunk of the store, through a reader that follows it, is intact.
void check_reader(ContainerReader& rd, uint64_t now) {
    T_CHECK(rd.keyframes.count() >= 1 && rd.keyframes[0].prefix.kind == AGES_REPLAY_KEYF_FULL);
    T_CHECK(rd.start_us() <= (now > kRing ? now - kRing : 0));
    T_CHECK(rd.end_us() == now);
    Buf out;
    out.host = test_host();
    for (uint32_t i = 0; i < rd.chunks.count(); ++i) T_CHECK_OK(rd.load_chunk(i, out));
    out.release();
}

void check_snapshot(MemoryStore& store, uint64_t now) {
    Buf snap;
    const ages_writer out = writer_to(snap);
    T_CHECK_OK(store.snapshot(now - 10 * kSec, now, &out));
    T_CHECK_OK(open_all(snap.data, snap.size));
    MemSource src(snap.data, snap.size);
    ContainerReader rd;
    T_CHECK_OK(rd.open(test_host(), &src));
    // keyframes every 5 s, FULL every 10 s: the clip starts at the FULL one at or before `from`
    const uint64_t want = (now - 10 * kSec) / (10 * kSec) * (10 * kSec);
    T_CHECK(rd.finalized && rd.summary.flags == AGES_REPLAY_FILEF_FINALIZED);
    T_CHECK(rd.start_us() == want && rd.end_us() == now && rd.summary.duration_us == now - want);
    T_CHECK(rd.data_chunks.count() == (now - want) / kSec);
    // every keyframe after it is a seek point of the clip, FULL and DELTA alternating
    Buf loaded; // the index has no sizes: they are known once a chunk has been read
    loaded.host = test_host();
    for (uint32_t i = 0; i < rd.chunks.count(); ++i) T_CHECK_OK(rd.load_chunk(i, loaded));
    loaded.release();
    T_CHECK(rd.keyframes.count() == (now - kSec - want) / (5 * kSec) + 1);
    for (uint32_t i = 0; i < rd.keyframes.count(); ++i) {
        const ages_replay_keyframe_prefix& p = rd.keyframes[i].prefix;
        const uint32_t at = rd.keyframes[i].chunk, data = (uint32_t)((p.time_us - want) / kSec);
        T_CHECK(p.keyframe_index == i && p.base_full_index == i - i % 2 && p.time_us == want + i * 5 * kSec);
        T_CHECK(p.kind == (i % 2 ? AGES_REPLAY_KEYF_DELTA : AGES_REPLAY_KEYF_FULL));
        T_CHECK(p.data_chunk_seq == rd.chunks[at].seq + 1 && p.data_chunk_seq == rd.chunks[rd.data_chunks[data]].seq);
        uint64_t before = 0;
        for (uint32_t d = 0; d < data; ++d) before += rd.chunks[rd.data_chunks[d]].mem_size;
        T_CHECK(p.stream_offset == before);
        T_CHECK(rd.keyframe_at_or_before(p.time_us + kSec / 2) == (int32_t)i);
    }
    for (uint32_t i = 0; i < rd.chunks.count(); ++i) T_CHECK(rd.chunks[i].seq == i);
    T_CHECK(rd.markers.count() >= 1);
    // a segment starts every 100 s: the clip carries the one in effect at its start
    T_CHECK(rd.segments.count() >= 1 && rd.segments[0].time_us == want / (100 * kSec) * (100 * kSec));
    rd.release();
    save_corpus("snapshot.agrp", snap);
    snap.release();
}

// A saved and reloaded store holds the same bytes and chunks, and snapshots identically.
void check_state(MemoryStore& store) {
    Buf state, again, clip_a, clip_b;
    state.host = again.host = test_host();
    T_CHECK_OK(store.save_state(state));
    MemoryStore copy;
    copy.init(test_host());
    Reader r(state.data, state.size);
    T_CHECK_OK(copy.load_state(r));
    T_CHECK(r.ok && r.remaining() == 0 && copy.chunks.count() == store.chunks.count());
    T_CHECK(copy.base_offset == store.base_offset && copy.end_offset() == store.end_offset());
    T_CHECK_OK(copy.save_state(again));
    T_CHECK(again.size == state.size && memcmp(again.data, state.data, state.size) == 0);
    const ages_writer wa = writer_to(clip_a), wb = writer_to(clip_b);
    T_CHECK_OK(store.snapshot(0, ~0ull, &wa));
    T_CHECK_OK(copy.snapshot(0, ~0ull, &wb));
    T_CHECK(clip_a.size == clip_b.size && memcmp(clip_a.data, clip_b.data, clip_a.size) == 0);
    for (uint64_t cut = 0; cut < state.size; cut += 97) {
        MemoryStore bad;
        bad.init(test_host());
        Reader rc(state.data, cut);
        T_CHECK(bad.load_state(rc) == AGES_ERR_CORRUPT_DATA);
        bad.release();
    }
    copy.release();
    state.release();
    again.release();
    clip_a.release();
    clip_b.release();
}

void test_ring(uint32_t seconds) {
    Rng rng(21);
    MemoryStore store;
    store.init(test_host());
    ContainerWriter w;
    T_CHECK_OK(begin_file(w, store));
    ContainerReader follow;
    Buf body, data, scratch;
    uint32_t key = 0;
    uint64_t early_peak = 0, late_peak = 0;
    for (uint32_t s = 0; s < seconds; ++s) {
        const uint64_t t = s * kSec, now = t + kSec;
        if (s % 100 == 0) T_CHECK_OK(store.add_segment(t, "phase"));
        if (s % 5 == 0) {
            fill(body, 800, false, rng);
            const bool full = key % 2 == 0;
            T_CHECK_OK(write_keyf(w, key, full ? AGES_REPLAY_KEYF_FULL : AGES_REPLAY_KEYF_DELTA,
                                  full ? key : key - 1, t, body, false, scratch));
            ++key;
        }
        fill(data, 3000 + rng.below(1000), rng.below(2) != 0, rng);
        T_CHECK_OK(w.write_chunk(AGES_REPLAY_CHUNK_DATA, data.data, data.size, t, now, 3, false, nullptr));
        if (s % 7 == 0) T_CHECK_OK(set_marker(w, "score", "g", t, data.data, 16 + rng.below(40)));
        if (s % 3 == 0) {
            char name[24];
            snprintf(name, sizeof name, "m%u", s);
            T_CHECK_OK(set_marker(w, name, "g", t, "x", 1));
        }
        T_CHECK_OK(w.update_summary(now, 0));
        if (now > kRing) T_CHECK_OK(store.trim(now - kRing));

        uint64_t& peak = s < 60 ? early_peak : late_peak;
        if (store.memory_bytes() > peak) peak = store.memory_bytes();

        if (s == 0) T_CHECK_OK(follow.open_store(test_host(), &store));
        else if (s % 13 == 0) {
            T_CHECK_OK(follow.refresh());
            check_reader(follow, now);
        }
        if (s == 8) { // not trimmed yet: a plain scan of the source sees the same chunks
            ContainerReader a, b;
            T_CHECK_OK(a.open(test_host(), store.as_source()));
            T_CHECK_OK(b.open_store(test_host(), &store));
            T_CHECK(a.chunks.count() == b.chunks.count() && a.keyframes.count() == b.keyframes.count() &&
                    a.markers.count() == b.markers.count());
            a.release();
            b.release();
        }
        if (s > 25 && s % 11 == 0) check_snapshot(store, now);
        if (s == 5 || s == 205) check_state(store);
    }
    // re-setting a marker that has left the window brings it back into the ring
    T_CHECK_OK(follow.refresh());
    const uint32_t before = follow.markers.count();
    T_CHECK_OK(set_marker(w, "m0", "g", seconds * kSec, "x", 1));
    T_CHECK_OK(follow.refresh());
    T_CHECK(follow.markers.count() == before + 1);

    // the trimmed gap is not readable through the source
    const uint8_t* p = nullptr;
    T_CHECK(store.base_offset > store.head_end);
    T_CHECK(store.as_source()->get(store.head_end, 40, 0, &p) == AGES_ERR_NOT_FOUND);
    T_CHECK(store.as_source()->get(store.end_offset(), 1, 0, &p) == AGES_ERR_NOT_FOUND);
    T_CHECK(store.as_source()->get(~0ull, 40, 0, &p) == AGES_ERR_NOT_FOUND);
    printf("store memory: peak %llu bytes in the first minute, %llu later\n", (unsigned long long)early_peak,
           (unsigned long long)late_peak);
    // 10 minutes write about 2 MiB; a 20-30 s window must stay far below that.
    T_CHECK(early_peak && late_peak < 256 * 1024);

    follow.release();
    body.release();
    data.release();
    scratch.release();
    w.release();
    store.release();
}

} // namespace

int main() {
    test_ring(600); // ten minutes of recording
    T_CHECK(test_host_live_bytes() == 0);
    return t_finish("test_memory_store");
}
