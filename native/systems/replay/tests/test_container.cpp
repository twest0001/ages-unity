// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_container.cpp - write/read round trip, live and torn files, hostile inputs (AGES own code, MIT).
#include "replay_test_util.hpp"

using namespace rt;

namespace {

// ---- round trip -------------------------------------------------------------

struct Expected { // payload of one chunk by seq
    Buf bytes;
    uint32_t type = 0;
};

struct Big {
    static constexpr uint32_t kData = 100, kKeys = 12, kMarkers = 20, kMaxSeq = 256;
    FileSink sink;
    Expected expect[kMaxSeq];
    uint64_t marker_time[kMarkers] = {};
    uint32_t marker_size[kMarkers] = {};
    uint8_t marker_byte[kMarkers] = {};
    uint64_t end_us = 0;

    void keep(uint32_t seq, uint32_t type, const void* p, uint64_t n) {
        T_CHECK(seq < kMaxSeq);
        expect[seq].type = type;
        expect[seq].bytes.host = test_host();
        expect[seq].bytes.clear();
        T_CHECK(expect[seq].bytes.append(p, n));
    }

    // The writer goes through an OpQueue, drained into the "file" after every step.
    void drain(OpQueue& q) {
        ages_replay_write_op ops[8];
        uint32_t n = 0;
        const ages_result r = q.drain(nullptr, 0, &n);
        T_CHECK(r == (n ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK) && n <= 8);
        T_CHECK_OK(q.drain(ops, 8, &n));
        for (uint32_t i = 0; i < n; ++i)
            T_CHECK_OK(ops[i].kind == AGES_REPLAY_OP_APPEND ? sink.append(ops[i].offset, ops[i].data, ops[i].size)
                                                            : sink.patch(ops[i].offset, ops[i].data, ops[i].size));
        T_CHECK(q.pending_bytes() == 0);
    }

    void write(bool finalize) {
        Rng rng(1);
        OpQueue q;
        q.init(test_host());
        ContainerWriter w;
        T_CHECK_OK(begin_file(w, q));
        drain(q);
        Buf data, body, scratch;
        uint32_t keys = 0, markers = 0, replaced = 0;
        uint64_t t = 1000000;
        for (uint32_t d = 0; d < kData; ++d) {
            if (d % 9 == 0 && keys < kKeys) {
                const bool full = keys % 4 == 0;
                fill(body, 100 + rng.below(5000), rng.below(2) != 0, rng);
                const uint32_t seq = w.next_seq;
                T_CHECK_OK(write_keyf(w, keys, full ? AGES_REPLAY_KEYF_FULL : AGES_REPLAY_KEYF_DELTA, keys - keys % 4,
                                      t, body, false, scratch));
                keep(seq, AGES_REPLAY_CHUNK_KEYF, scratch.data, scratch.size);
                drain(q);
                ++keys;
            }
            if (d % 5 == 0 && markers < kMarkers) set(w, q, markers++, 32 + rng.below(600), t, rng);
            const uint64_t size = d % 10 == 3 ? (1u << 20) - rng.below(1000) : 1 + rng.below(40000);
            fill(data, size, d % 3 != 0, rng);
            uint32_t seq = 0;
            T_CHECK_OK(w.write_chunk(AGES_REPLAY_CHUNK_DATA, data.data, data.size, t, t + 1000000, 3, false, &seq));
            keep(seq, AGES_REPLAY_CHUNK_DATA, data.data, data.size);
            T_CHECK_OK(w.update_summary(t, 0));
            drain(q);
            t += 1000000;
            // Replace 5 markers with a smaller payload (in place) and 5 with a much larger one.
            if (d >= 50 && replaced < 10) {
                const uint32_t m = replaced++;
                const uint32_t before = w.next_seq;
                set(w, q, m, m < 5 ? marker_size[m] / 2 : marker_size[m] + 4000, t, rng);
                T_CHECK(w.next_seq == (m < 5 ? before : before + 1));
            }
        }
        T_CHECK(keys == kKeys && markers == kMarkers && replaced == 10);
        T_CHECK(w.write_chunk(AGES_REPLAY_CHUNK_DATA, "x", 1, 0, 1, 3, false, nullptr) == AGES_ERR_INVALID_ARG);
        T_CHECK_OK(w.add_segment(1000000, "first"));
        T_CHECK_OK(w.add_segment(9000000, "second"));
        end_us = t;
        if (finalize) {
            T_CHECK_OK(w.finalize(t - 1000000));
            T_CHECK(w.write_chunk(AGES_REPLAY_CHUNK_DATA, "x", 1, t, t, 3, false, nullptr) == AGES_ERR_STATE);
        }
        drain(q);
        data.release();
        body.release();
        scratch.release();
        q.release();
        w.release();
    }

    // Marker data starts with a byte that changes on every set. The 10 markers that get replaced
    // are incompressible, so their disk size follows their data size.
    void set(ContainerWriter& w, OpQueue& q, uint32_t i, uint32_t size, uint64_t t, Rng& rng) {
        char name[16];
        snprintf(name, sizeof name, "marker%u", i);
        Buf d;
        fill(d, size, i >= 10 && (i & 1) == 0, rng);
        marker_byte[i] = (uint8_t)rng.next();
        if (size) d.data[0] = marker_byte[i];
        marker_size[i] = size;
        marker_time[i] = t;
        T_CHECK_OK(set_marker(w, name, "g", t, d.data, d.size));
        drain(q);
        d.release();
    }

    ~Big() {
        for (Expected& e : expect) e.bytes.release();
    }

    void verify(ContainerReader& rd, ages_result (*load)(ContainerReader&, uint32_t, Buf&, void*), void* user) {
        T_CHECK(rd.keyframes.count() == kKeys && rd.markers.count() == kMarkers && rd.data_chunks.count() == kData);
        T_CHECK(rd.head.strings.count() == 4 && strcmp(rd.head.strings[3], "arena") == 0);
        T_CHECK(rd.head.fixed.tick_rate == 60 && rd.summary.game_protocol == 7);
        Buf out;
        out.host = test_host();
        for (uint32_t i = 1; i < rd.chunks.count(); ++i) {
            const ChunkInfo c = rd.chunks[i];
            T_CHECK_OK(load(rd, i, out, user));
            if (c.type == AGES_REPLAY_CHUNK_MARK) continue;
            const Expected& e = expect[c.seq];
            T_CHECK(e.type == c.type && e.bytes.size == out.size && memcmp(e.bytes.data, out.data, out.size) == 0);
        }
        bool seen[kMarkers] = {};
        for (uint32_t k = 0; k < rd.markers.count(); ++k) {
            T_CHECK_OK(load(rd, rd.markers[k].chunk, out, user));
            MarkerView v;
            T_CHECK_OK(marker_parse(out.data, out.size, &v));
            uint32_t i = 0;
            for (uint32_t j = 6; j < v.prefix.name_len; ++j) i = i * 10 + (uint32_t)(v.name[j] - '0');
            T_CHECK(i < kMarkers && !seen[i]);
            seen[i] = true;
            T_CHECK(v.prefix.data_size == marker_size[i] && v.data[0] == marker_byte[i]);
            T_CHECK(v.prefix.time_start_us == marker_time[i] && rd.markers[k].group_id == ages_name_id("g"));
        }
        Rng rng(9);
        for (int n = 0; n < 1000; ++n) {
            const uint64_t t = rng.next() % (end_us + 2000000);
            int32_t key = -1, data = -1;
            for (uint32_t k = 0; k < rd.keyframes.count(); ++k)
                if (rd.keyframes[k].prefix.time_us <= t) key = (int32_t)k;
            for (uint32_t k = 0; k < rd.data_chunks.count() && data < 0; ++k)
                if (rd.chunks[rd.data_chunks[k]].time_end_us >= t) data = (int32_t)rd.data_chunks[k];
            T_CHECK(rd.keyframe_at_or_before(t) == key && rd.data_chunk_for(t) == data);
        }
        out.release();
    }
};

// A pull source: `get` asks, serve() answers 1-3 requests; only the last 3 answers are kept.
struct PullSource final : ByteSource {
    const uint8_t* data = nullptr;
    uint64_t size = 0;
    struct Req { uint64_t offset, size; };
    Req pending[8] = {};
    uint32_t npending = 0;
    struct Have { Req r; Buf bytes; bool used; } have[3] = {};
    uint32_t next = 0;
    uint64_t requests = 0;
    Rng rng{3};

    ages_result get(uint64_t offset, uint64_t n, uint32_t, const uint8_t** out) override {
        if (offset > size || n > size - offset) return AGES_ERR_NOT_FOUND;
        for (Have& h : have)
            if (h.used && h.r.offset == offset && h.r.size == n) {
                *out = h.bytes.data;
                return AGES_OK;
            }
        for (uint32_t i = 0; i < npending; ++i)
            if (pending[i].offset == offset && pending[i].size == n) return AGES_REPLAY_PENDING;
        T_CHECK(npending < 8);
        pending[npending++] = Req{offset, n};
        ++requests;
        return AGES_REPLAY_PENDING;
    }
    uint64_t known_size() const override { return size; }
    void serve() {
        for (uint32_t n = 1 + rng.below(3); n && npending; --n) {
            Have& h = have[next++ % 3];
            h.r = pending[0];
            h.used = true;
            h.bytes.host = test_host();
            h.bytes.clear();
            T_CHECK(h.bytes.append(data + h.r.offset, h.r.size));
            memmove(pending, pending + 1, --npending * sizeof(Req));
        }
    }
    ~PullSource() {
        for (Have& h : have) h.bytes.release();
    }
};

ages_result load_now(ContainerReader& rd, uint32_t i, Buf& out, void*) { return rd.load_chunk(i, out); }
ages_result load_pull(ContainerReader& rd, uint32_t i, Buf& out, void* user) {
    for (int step = 0; step < 100; ++step) {
        const ages_result r = rd.load_chunk(i, out);
        if (r != AGES_REPLAY_PENDING) return r;
        static_cast<PullSource*>(user)->serve();
    }
    return AGES_ERR_INTERNAL;
}

ages_result open_pull(ContainerReader& rd, PullSource& src) {
    for (int step = 0; step < 100000; ++step) {
        const ages_result r = rd.open(test_host(), &src);
        if (r != AGES_REPLAY_PENDING) return r;
        src.serve();
    }
    return AGES_ERR_INTERNAL;
}

void same_tables(const ContainerReader& a, const ContainerReader& b) {
    T_CHECK(a.chunks.count() == b.chunks.count() && a.keyframes.count() == b.keyframes.count());
    for (uint32_t i = 0; i < a.chunks.count() && i < b.chunks.count(); ++i) {
        const ChunkInfo &x = a.chunks[i], &y = b.chunks[i];
        T_CHECK(x.type == y.type && x.offset == y.offset && x.seq == y.seq && x.time_start_us == y.time_start_us &&
                x.time_end_us == y.time_end_us);
    }
}

void test_round_trip() {
    Big* big = new Big;
    big->write(true);
    const Buf& file = big->sink.file;
    {
        MemSource mem(file.data, file.size);
        ContainerReader a, b;
        T_CHECK_OK(a.open(test_host(), &mem));
        T_CHECK(a.finalized && (a.summary.flags & AGES_REPLAY_FILEF_FINALIZED));
        T_CHECK(a.segments.count() == 2 && a.segments[1].time_us == 9000000 && a.segments[1].name_len == 6);
        big->verify(a, load_now, nullptr);

        PullSource pull;
        pull.data = file.data;
        pull.size = file.size;
        T_CHECK_OK(open_pull(b, pull));
        big->verify(b, load_pull, &pull);
        same_tables(a, b);
        a.release();
        b.release();
    }

    // How many VOID chunks the 5 outgrown markers left behind.
    uint32_t voids = 0;
    for (uint64_t at = 256; at + 40 <= file.size;) {
        ages_replay_chunk_header h;
        memcpy(&h, file.data + at, sizeof h);
        voids += h.type == AGES_REPLAY_CHUNK_VOID;
        at += 40 + pad8(h.disk_size);
    }
    T_CHECK(voids == 5);
    delete big;
}

void test_live_and_torn() {
    Big* big = new Big;
    big->write(false);
    const Buf& file = big->sink.file;
    MemSource all(file.data, file.size);
    ContainerReader full;
    T_CHECK_OK(full.open(test_host(), &all));
    T_CHECK(!full.finalized && (full.summary.flags & AGES_REPLAY_FILEF_LIVE));
    big->verify(full, load_now, nullptr);

    {
        PullSource pull;
        pull.data = file.data;
        pull.size = file.size;
        ContainerReader rd;
        T_CHECK_OK(open_pull(rd, pull));
        same_tables(full, rd);
        rd.release();
    }
    {
        MemSource unknown(file.data, file.size);
        unknown.size_known = false;
        ContainerReader rd;
        T_CHECK_OK(rd.open(test_host(), &unknown));
        same_tables(full, rd);
        rd.release();
    }

    const uint64_t head_end = full.chunks[1].offset;
    Rng rng(11);
    for (int n = 0; n < 50; ++n) {
        const uint64_t cut = head_end + rng.next() % (file.size - head_end);
        uint32_t whole = 0;
        while (whole < full.chunks.count() &&
               full.chunks[whole].offset + 40 + full.chunks[whole].disk_size <= cut)
            ++whole;
        MemSource src(file.data, cut);
        src.size_known = n % 2 == 0;
        ContainerReader rd;
        T_CHECK_OK(rd.open(test_host(), &src));
        T_CHECK(rd.chunks.count() == whole);
        // The file grows again: refresh() picks up where the scan stopped.
        src.size = cut + (file.size - cut) / 2;
        T_CHECK_OK(rd.refresh());
        src.size = file.size;
        T_CHECK_OK(rd.refresh());
        same_tables(full, rd);
        T_CHECK(rd.markers.count() == Big::kMarkers);
        rd.release();
    }
    T_CHECK(open_all(file.data, 200) == AGES_ERR_CORRUPT_DATA);          // torn summary
    T_CHECK(open_all(file.data, head_end - 10) == AGES_ERR_CORRUPT_DATA); // torn HEAD
    full.release();
    delete big;
}

// A live reader sees a marker replaced by VOID + append, and the finalizing INDX.
void test_live_follow() {
    FileSink sink;
    ContainerWriter w;
    T_CHECK_OK(begin_file(w, sink));
    T_CHECK_OK(set_marker(w, "a", "g", 1, "x", 1));
    MemSource src(sink.file.data, sink.file.size);
    ContainerReader rd;
    T_CHECK_OK(rd.open(test_host(), &src));
    T_CHECK(rd.markers.count() == 1);
    const char big[200] = {};
    T_CHECK_OK(set_marker(w, "a", "g", 2, big, sizeof big));
    T_CHECK_OK(w.finalize(0));
    src.data = sink.file.data;
    src.size = sink.file.size;
    T_CHECK_OK(rd.refresh());
    T_CHECK(rd.markers.count() == 1 && rd.markers[0].prefix.time_start_us == 2 && rd.finalized);
    rd.release();
    w.release();
}

// ---- hot-swap state ---------------------------------------------------------

// Writer and queue are saved, destroyed and reloaded in the middle of a recording: the file
// must come out byte for byte the same.
void test_state() {
    Buf files[2];
    for (int swap = 0; swap < 2; ++swap) {
        FileSink sink;
        OpQueue q;
        q.init(test_host());
        ContainerWriter w;
        T_CHECK_OK(begin_file(w, q));
        T_CHECK_OK(set_marker(w, "a", "g", 1, "one", 3));
        T_CHECK_OK(w.add_segment(0, "lobby"));
        T_CHECK_OK(w.write_chunk(AGES_REPLAY_CHUNK_DATA, "frames", 6, 0, 10, 3, false, nullptr));
        if (swap) {
            Buf state;
            state.host = test_host();
            T_CHECK_OK(q.save_state(state));
            T_CHECK_OK(w.save_state(state));
            q.release();
            w.release();
            OpQueue q2;
            q2.init(test_host());
            ContainerWriter w2;
            Reader r(state.data, state.size);
            T_CHECK_OK(q2.load_state(r));
            T_CHECK_OK(w2.load_state(test_host(), &q, r));
            T_CHECK(r.ok && r.remaining() == 0);
            q = q2; // plain buffers: the queue moves back to the address the writer writes to
            w = w2;
            // every truncation of the state is refused, never crashes
            for (uint64_t cut = 0; cut < state.size; ++cut) {
                OpQueue q3;
                q3.init(test_host());
                ContainerWriter w3;
                Reader rc(state.data, cut);
                ages_result res = q3.load_state(rc);
                if (res == AGES_OK) res = w3.load_state(test_host(), &q3, rc);
                T_CHECK(res == AGES_ERR_CORRUPT_DATA);
                q3.release();
                w3.release();
            }
            state.release();
        }
        T_CHECK_OK(set_marker(w, "a", "g", 2, "two", 3)); // in place
        T_CHECK_OK(w.write_chunk(AGES_REPLAY_CHUNK_DATA, "more", 4, 10, 20, 3, false, nullptr));
        T_CHECK_OK(w.finalize(20));
        ages_replay_write_op ops[16];
        uint32_t n = 0;
        T_CHECK_OK(q.drain(ops, 16, &n));
        for (uint32_t i = 0; i < n; ++i)
            T_CHECK_OK(ops[i].kind == AGES_REPLAY_OP_APPEND ? sink.append(ops[i].offset, ops[i].data, ops[i].size)
                                                            : sink.patch(ops[i].offset, ops[i].data, ops[i].size));
        T_CHECK_OK(open_all(sink.file.data, sink.file.size));
        files[swap].host = test_host();
        T_CHECK(files[swap].append(sink.file.data, sink.file.size));
        q.release();
        w.release();
    }
    T_CHECK(files[0].size == files[1].size && memcmp(files[0].data, files[1].data, files[0].size) == 0);
    files[0].release();
    files[1].release();
}

// ---- hostile inputs ---------------------------------------------------------

struct Hostile {
    FileSink base;
    Buf f; // working copy
    uint64_t at[16] = {};  // chunk header offsets, by seq
    int cases = 0;

    Hostile() {
        small_file(base, true, false);
        f.host = test_host();
        uint32_t seq = 0;
        for (uint64_t o = 256; o + 40 <= base.file.size && seq < 16; ++seq) {
            at[seq] = o;
            ages_replay_chunk_header h;
            memcpy(&h, base.file.data + o, sizeof h);
            o += 40 + pad8(h.disk_size);
        }
    }
    ~Hostile() { f.release(); }
    // seq: 0 HEAD, 1 KEYF0, 2 DATA, 3 MARK kill (VOIDed), 4 KEYF1, 5 DATA, 6 MARK round, 7 MARK kill, 8 INDX
    void fresh() {
        f.clear();
        T_CHECK(f.append(base.file.data, base.file.size));
    }
    ages_replay_chunk_header header(uint32_t seq) {
        ages_replay_chunk_header h;
        memcpy(&h, f.data + at[seq], sizeof h);
        return h;
    }
    void put_header(uint32_t seq, const ages_replay_chunk_header& h) { memcpy(f.data + at[seq], &h, sizeof h); }
    uint8_t* payload(uint32_t seq) { return f.data + at[seq] + 40; }
    template <class T> void poke(uint64_t offset, T v) { memcpy(f.data + offset, &v, sizeof v); }
    void seal_chunk(uint32_t seq) {
        ages_replay_chunk_header h = header(seq);
        h.crc32 = crc32(payload(seq), h.disk_size);
        put_header(seq, h);
    }
    void seal_summary() {
        const uint32_t c = crc32(f.data, 200);
        poke(200, c);
    }
    ages_replay_index_entry* entry(uint32_t i) {
        return reinterpret_cast<ages_replay_index_entry*>(payload(8) + 8) + i;
    }
    void expect(ages_result want, const char* what) {
        const ages_result got = open_all(f.data, f.size);
        if (got != want) fprintf(stderr, "case '%s': got %d, want %d\n", what, got, want);
        T_CHECK(got == want);
        ++cases;
    }
    void corrupt(const char* what) { expect(AGES_ERR_CORRUPT_DATA, what); }
};

void test_hostile() {
    Hostile h;
    h.fresh();
    h.expect(AGES_OK, "unmodified");
    h.cases = 0;
    T_CHECK(h.header(8).type == AGES_REPLAY_CHUNK_INDX && h.header(3).type == AGES_REPLAY_CHUNK_VOID);
    T_CHECK((h.header(2).flags & AGES_REPLAY_CHUNKF_ZSTD) && !(h.header(5).flags & AGES_REPLAY_CHUNKF_ZSTD));

    // summary
    h.fresh(); h.poke<uint8_t>(0, 'X'); h.seal_summary(); h.corrupt("magic");
    h.fresh(); h.poke<uint32_t>(4, 2); h.seal_summary(); h.expect(AGES_ERR_VERSION, "newer format");
    h.fresh(); h.poke<uint32_t>(8, 255); h.seal_summary(); h.corrupt("summary_size");
    h.fresh(); h.poke<uint8_t>(72, 'X'); h.corrupt("summary CRC");
    h.fresh(); h.poke<uint32_t>(12, AGES_REPLAY_FILEF_FINALIZED | AGES_REPLAY_FILEF_ENCRYPTED); h.seal_summary(); h.corrupt("encrypted");
    h.fresh(); h.poke<uint32_t>(offsetof(ages_replay_file_summary, chunk_count), AGES_REPLAY_MAX_CHUNKS + 1); h.seal_summary(); h.corrupt("chunk_count");
    h.fresh(); h.poke<uint64_t>(offsetof(ages_replay_file_summary, index_offset), 8); h.seal_summary(); h.corrupt("index_offset < 256");
    h.fresh(); h.poke<uint64_t>(offsetof(ages_replay_file_summary, index_offset), h.f.size + 8); h.seal_summary(); h.corrupt("index_offset outside");

    // chunk headers
    auto edit = [&](uint32_t seq, const char* what, void (*fn)(ages_replay_chunk_header&)) {
        h.fresh();
        ages_replay_chunk_header c = h.header(seq);
        fn(c);
        h.put_header(seq, c);
        h.corrupt(what);
    };
    edit(2, "disk_size > 64 MiB", [](ages_replay_chunk_header& c) { c.disk_size = AGES_REPLAY_MAX_CHUNK_BYTES + 1; });
    edit(2, "mem_size > 64 MiB", [](ages_replay_chunk_header& c) { c.mem_size = AGES_REPLAY_MAX_CHUNK_BYTES + 1; });
    edit(5, "payload past the end", [](ages_replay_chunk_header& c) { c.disk_size = c.mem_size = 1 << 20; });
    edit(5, "time_end < time_start", [](ages_replay_chunk_header& c) { c.time_end_us = 0; });
    edit(5, "seq", [](ages_replay_chunk_header& c) { c.seq += 1; });
    edit(5, "raw mem_size != disk_size", [](ages_replay_chunk_header& c) { c.mem_size += 1; });
    edit(2, "content size != mem_size", [](ages_replay_chunk_header& c) { c.mem_size += 1; });
    h.fresh(); h.payload(5)[3] ^= 1; h.corrupt("payload CRC");

    // zstd bomb: a valid frame whose ratio is over 64, in place of the first DATA chunk
    {
        h.fresh();
        Buf zeros, packed;
        zeros.host = packed.host = test_host();
        T_CHECK(zeros.resize(1 << 16));
        T_CHECK_OK(zcompress(test_host(), 3, zeros.data, zeros.size, packed));
        ages_replay_chunk_header c = h.header(2);
        T_CHECK(packed.size <= pad8(c.disk_size) && zeros.size > packed.size * 64);
        memcpy(h.payload(2), packed.data, packed.size);
        c.disk_size = (uint32_t)packed.size;
        c.mem_size = (uint32_t)zeros.size;
        h.put_header(2, c);
        h.seal_chunk(2);
        h.corrupt("zstd bomb");
        zeros.release();
        packed.release();
    }

    // HEAD
    auto head_edit = [&](const char* what, ages_result want, uint32_t offset, uint32_t value, uint32_t width) {
        h.fresh();
        memcpy(h.payload(0) + offset, &value, width);
        h.seal_chunk(0);
        h.expect(want, what);
    };
    const uint32_t space = offsetof(ages_replay_head_fixed, space);
    head_edit("newer codec", AGES_ERR_VERSION, 0, 2, 4);
    head_edit("string_count", AGES_ERR_CORRUPT_DATA, offsetof(ages_replay_head_fixed, string_count), 1025, 4);
    head_edit("string longer than payload", AGES_ERR_CORRUPT_DATA, sizeof(ages_replay_head_fixed), 100, 1);
    head_edit("string > 255", AGES_ERR_CORRUPT_DATA, sizeof(ages_replay_head_fixed), 0x0280, 2);
    head_edit("space not unit", AGES_ERR_CORRUPT_DATA, space + offsetof(ages_space, up) + 4, 0x40000000 /* 2.0f */, 4);
    head_edit("space not orthogonal", AGES_ERR_CORRUPT_DATA, space + offsetof(ages_space, up), 0x3f800000, 4);
    head_edit("space NaN", AGES_ERR_CORRUPT_DATA, space + offsetof(ages_space, forward), 0x7fc00000, 4);
    head_edit("meters_per_unit 0", AGES_ERR_CORRUPT_DATA, space + offsetof(ages_space, meters_per_unit), 0, 4);
    h.fresh();
    {
        ages_replay_chunk_header c = h.header(2);
        c.type = AGES_REPLAY_CHUNK_HEAD;
        h.put_header(2, c);
        h.entry(2)->type = AGES_REPLAY_CHUNK_HEAD;
        h.seal_chunk(8);
        h.corrupt("second HEAD");
    }

    // INDX (entry i is not seq i after the VOID chunk: 0..2 match, then 3 = seq 4)
    auto index_edit = [&](const char* what, void (*fn)(Hostile&)) {
        h.fresh();
        fn(h);
        h.seal_chunk(8);
        h.corrupt(what);
    };
    index_edit("entry_count", [](Hostile& x) { const uint32_t n = 100; memcpy(x.payload(8), &n, 4); });
    index_edit("segment_count", [](Hostile& x) { const uint32_t n = 4097; memcpy(x.payload(8) + 4, &n, 4); });
    index_edit("offsets not increasing", [](Hostile& x) { x.entry(2)->offset = x.entry(1)->offset; });
    index_edit("entry past the end", [](Hostile& x) { x.entry(6)->offset = x.f.size + 64; });
    index_edit("entry type mismatch", [](Hostile& x) { x.entry(4)->type = AGES_REPLAY_CHUNK_MARK; });
    index_edit("entry time mismatch", [](Hostile& x) { x.entry(2)->time_end_us -= 1; });
    index_edit("overlapping DATA ranges", [](Hostile& x) { x.entry(4)->time_start_us = 5; });

    // keyframes (prefix is stored raw)
    auto key_edit = [&](const char* what, uint32_t seq, uint32_t field, uint32_t value) {
        h.fresh();
        memcpy(h.payload(seq) + field, &value, 4);
        h.seal_chunk(seq);
        h.corrupt(what);
    };
    key_edit("duplicate keyframe index", 4, offsetof(ages_replay_keyframe_prefix, keyframe_index), 0);
    key_edit("base_full_index > index", 4, offsetof(ages_replay_keyframe_prefix, base_full_index), 5);
    key_edit("delta chain without a FULL", 1, offsetof(ages_replay_keyframe_prefix, kind), AGES_REPLAY_KEYF_DELTA);
    key_edit("unknown keyframe kind", 4, offsetof(ages_replay_keyframe_prefix, kind), 9);
    key_edit("data_chunk_seq before", 4, offsetof(ages_replay_keyframe_prefix, data_chunk_seq), 4);
    key_edit("data_chunk_seq past", 4, offsetof(ages_replay_keyframe_prefix, data_chunk_seq), 7);

    // markers (small, so stored raw)
    auto mark_edit = [&](const char* what, uint32_t field, uint32_t value) {
        h.fresh();
        memcpy(h.payload(6) + field, &value, 4);
        h.seal_chunk(6);
        h.corrupt(what);
    };
    mark_edit("marker name_len > 255", offsetof(ages_replay_marker_prefix, name_len), 256);
    mark_edit("marker group past payload", offsetof(ages_replay_marker_prefix, group_len), 200);
    mark_edit("marker data_size > 1 MiB", offsetof(ages_replay_marker_prefix, data_size), (1 << 20) + 1);
    mark_edit("marker data past payload", offsetof(ages_replay_marker_prefix, data_size), 100);

    printf("hostile cases: %d\n", h.cases);
    T_CHECK(h.cases >= 22);
}

void test_corpus() {
    const char* names[4] = {"finalized.agrp", "live.agrp", "raw_finalized.agrp", "raw_live.agrp"};
    for (int i = 0; i < 4; ++i) {
        FileSink s;
        small_file(s, i % 2 == 0, i >= 2);
        T_CHECK_OK(open_all(s.file.data, s.file.size));
        save_corpus(names[i], s.file);
    }
}

} // namespace

int main() {
    test_round_trip();
    T_CHECK(test_host_live_bytes() == 0);
    test_live_and_torn();
    test_live_follow();
    test_state();
    test_hostile();
    test_corpus();
    T_CHECK(test_host_live_bytes() == 0);
    return t_finish("test_container");
}
