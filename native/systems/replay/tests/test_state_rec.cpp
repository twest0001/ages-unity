// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_state_rec.cpp - hot-swapping the recorder in the middle of a recording changes no
// output byte; corrupted state blobs are refused (AGES own code).
#include "replay_session.hpp"

using namespace rt;

static void swap(Lib& lib, Buf& blob) {
    blob.clear();
    const ages_writer wr = { &blob, bytes_write };
    T_CHECK_OK(lib.desc->state_save(lib.ctx, &wr));
    lib.close();
    lib.open();
    T_CHECK_OK(lib.desc->state_load(lib.ctx, blob.data, blob.size));
}

struct Result {
    uint64_t file = 0, ops = 0, snaps = 0;
};

static Result run(uint32_t storage, double ring_seconds, uint32_t swaps) {
    Lib lib;
    lib.open();
    Result r;
    {
        Config c;
        c.objects = 80;
        c.storage = storage;
        c.ring_seconds = ring_seconds;
        c.keyframe_interval_s = 4.0;
        c.churn_permille = 120;
        Session s(lib, c);
        s.create();
        Bytes blob, snap;
        const ages_writer wr = { &snap.b, bytes_write };
        Rng where(99);
        const uint32_t frames = 60 * 30;
        uint32_t left = swaps;
        for (uint32_t f = 0; f < frames; ++f) {
            // A class registered between frames is still pending when the swap happens.
            if (f == 300) s.register_class(1);
            if (swaps && (f == 300 || where.below(frames - f) < left)) {
                swap(lib, blob.b);
                if (left) --left;
            }
            s.step();
            if (storage == AGES_REPLAY_STORAGE_FILE_OPS && f % 7 == 0) s.drain();
            if ((storage == AGES_REPLAY_STORAGE_MEMORY_RING || ring_seconds > 0) && f % 500 == 499) {
                snap.b.clear();
                T_CHECK_OK(lib.api->snapshot(lib.ctx, s.rec, 0, 1e9, &wr));
                r.snaps = fnv(snap.b.data, (size_t)snap.b.size, r.snaps);
            }
        }
        s.finish();
        r.file = fnv(s.file.b.data, (size_t)s.file.b.size);
        r.ops = fnv(s.op_log.b.data, (size_t)s.op_log.b.size);
        if (storage == AGES_REPLAY_STORAGE_FILE_OPS) {
            const Decoded d = decode(s.file.b.data, s.file.b.size, s.frames);
            T_CHECK(d.ok && d.frames == frames);
        }
        T_CHECK_OK(lib.api->destroy_recorder(lib.ctx, s.rec));
    }
    lib.close();
    return r;
}

static void identical(uint32_t storage, double ring_seconds) {
    const Result a = run(storage, ring_seconds, 0), b = run(storage, ring_seconds, 25);
    T_CHECK(a.file == b.file);
    T_CHECK(a.ops == b.ops);
    T_CHECK(a.snaps == b.snaps);
}

static void inside_frame_and_handles() {
    Lib lib;
    lib.open();
    Bytes blob;
    const ages_writer wr = { &blob.b, bytes_write };
    {
        Config c;
        c.objects = 5;
        c.extras = false;
        Session a(lib, c), b(lib, c);
        a.create();
        b.create();
        ages_replay_recorder dead = a.rec;
        T_CHECK_OK(lib.api->destroy_recorder(lib.ctx, a.rec));
        T_CHECK_OK(lib.api->begin_frame(lib.ctx, b.rec, 0, 0));
        T_CHECK(lib.desc->state_save(lib.ctx, &wr) == AGES_ERR_STATE);
        uint32_t jobs = 0;
        T_CHECK_OK(lib.api->end_frame(lib.ctx, b.rec, AGES_REPLAY_ENDF_INLINE, &jobs));
        blob.b.clear();
        swap(lib, blob.b);
        T_CHECK(lib.desc->state_load(lib.ctx, blob.b.data, blob.b.size) == AGES_ERR_STATE); // not empty
        ages_replay_recorder_stats st = {};
        st.size = sizeof st;
        T_CHECK_OK(lib.api->get_recorder_stats(lib.ctx, b.rec, &st));
        T_CHECK(lib.api->get_recorder_stats(lib.ctx, dead, &st) == AGES_ERR_INVALID_HANDLE);
        // A new recorder reuses the free slot with a new generation, before and after.
        a.create();
        T_CHECK(a.rec.id != dead.id && (uint32_t)a.rec.id == (uint32_t)dead.id);
    }
    lib.close();
}

// ---- corrupted blobs -----------------------------------------------------------

struct Patch {
    uint64_t at;
    uint64_t value;
    uint32_t bytes;
};

static void fix_header(Buf& b, bool size_and_crc) {
    if (!size_and_crc || b.size < 48) return;
    const uint64_t total = b.size;
    memcpy(b.data + 16, &total, 8);
    const uint32_t crc = crc32(b.data + 48, b.size - 48);
    memcpy(b.data + 40, &crc, 4);
}

static void corrupted() {
    Lib lib;
    lib.open();
    Bytes good, bad;
    {
        Config c;
        c.objects = 5;
        c.extras = false;
        c.churn_permille = 0;
        Session s(lib, c);
        s.create();
        for (uint32_t f = 0; f < 10; ++f) s.step();
        const ages_writer wr = { &good.b, bytes_write };
        T_CHECK_OK(lib.desc->state_save(lib.ctx, &wr));
        T_CHECK_OK(lib.api->destroy_recorder(lib.ctx, s.rec));
    }
    lib.close();

    // Offsets: header 48, RCTX header + 20 bytes (+4 padding), RREC header at 96, payload 120.
    const uint64_t P = 120, cfg = P + 8, counters = cfg + 88, policy = counters + 72, name = policy + 40,
                   classes = name + 256;
    uint64_t class_len = 0;
    memcpy(&class_len, good.b.data + classes + 4, 8);
    const uint64_t slots = classes + 4 + 8 + class_len, slot0 = slots + 4;
    T_CHECK(good.b.data[slot0] == 1);

    const Patch patches[] = {
        { 12, 99, 4 },                  // chunk count
        { 72, 0xFFFFFFFFu, 4 },         // recorder pool size
        { 76, 0, 4 },                   // generation 0
        { 80, 2, 4 },                   // more free slots than slots
        { 80, 1, 4 },                   // a free list that does not fit the chunk
        { 84, 65, 4 },                  // player pool size
        { 112, 1ull << 40, 8 },         // chunk size
        { P, 2, 4 },                    // recorder id: index
        { P + 4, 9, 4 },                // recorder id: generation
        { cfg, 3, 4 },                  // storage
        { cfg + 8, 0x7FF8000000000000ull, 8 }, // keyframe interval NaN
        { cfg + 44, 0, 4 },             // max objects
        { cfg + 48, 0, 8 },             // memory budget
        { counters + 56, 5000, 4 },     // segment index
        { counters + 60, 2, 4 },        // finalized flag
        { policy + 16, 0, 4 },          // full_every
        { name + 255, 'x', 1 },         // unterminated segment name
        { classes, 0x7FFFFFFFu, 4 },    // class count
        { classes + 4, 1ull << 33, 8 }, // class length
        { slots, 0x7FFFFFFFu, 4 },      // slot count
        { slot0, 2, 1 },                // live flag
        { slot0 + 1, 0, 8 },            // zero key
        { slot0 + 17, 7, 4 },           // class index
        { slot0 + 25, 0x10, 4 },        // written mask beyond the channels
        { slot0 + 33, 0x100, 4 },       // unknown slot flag
    };
    uint32_t cases = 0;
    auto expect_failure = [&](const char* what, uint64_t arg) {
        ++cases;
        Lib l;
        l.open();
        const ages_result rc = l.desc->state_load(l.ctx, bad.b.data, bad.b.size);
        if (rc >= 0) fprintf(stderr, "AGES-FAIL accepted a corrupt blob: %s %llu\n", what, (unsigned long long)arg), ++t_failures;
        // The context is empty and usable.
        Bytes after;
        const ages_writer wr = { &after.b, bytes_write };
        T_CHECK_OK(l.desc->state_save(l.ctx, &wr));
        T_CHECK(after.b.size == 48 + 24 + 16);
        l.close();
    };
    auto reset = [&] {
        bad.b.clear();
        T_CHECK(bad.b.append(good.b.data, good.b.size));
    };
    for (const Patch& p : patches) {
        reset();
        memcpy(bad.b.data + p.at, &p.value, p.bytes);
        fix_header(bad.b, true);
        expect_failure("patch at", p.at);
    }
    const uint64_t cuts[] = { 0, 47, 48, 95, 130, slot0 + 3, good.b.size - 1 };
    for (uint64_t n : cuts) {
        reset();
        bad.b.size = n;
        fix_header(bad.b, true);
        expect_failure("truncated to", n);
    }
    const Patch header[] = { { 0, 1, 4 }, { 4, 2, 4 }, { 8, 2, 4 }, { 16, 100, 8 }, { 24, 'x', 1 }, { 40, 0, 4 } };
    for (const Patch& p : header) {
        reset();
        memcpy(bad.b.data + p.at, &p.value, p.bytes);
        expect_failure("header at", p.at);
    }
    T_CHECK(cases >= 30);
}

// ---- incompatible state format ---------------------------------------------------
// A hot swap to a build whose state format differs must be refused with AGES_ERR_VERSION,
// leaving the new context empty and the old one untouched (the loader then keeps the old
// image; its preflight and rollback are covered by native/tests/loader/test_loader.cpp).
static void incompatible_format() {
    Lib old_lib;
    old_lib.open();
    Config c;
    c.objects = 5;
    c.extras = false;
    c.churn_permille = 0;
    Session s(old_lib, c);
    s.create();
    for (uint32_t f = 0; f < 10; ++f) s.step();
    Bytes good, bad, before, after;
    const ages_writer wr_good = { &good.b, bytes_write };
    T_CHECK_OK(old_lib.desc->state_save(old_lib.ctx, &wr_good));

    struct Case {
        const char* what;
        uint64_t at;
        uint32_t value;
        bool fix_crc;
    };
    const Case cases[] = {
        { "newer schema", 8, AGES_REPLAY_STATE_SCHEMA + 1, false },
        { "older schema", 8, AGES_REPLAY_STATE_SCHEMA - 1, false },
        { "newer context chunk", 48 + 4, 0xFFFFu, true },
        { "newer recorder chunk", 96 + 4, 0xFFFFu, true },
    };
    for (const Case& k : cases) {
        bad.b.clear();
        T_CHECK(bad.b.append(good.b.data, good.b.size));
        memcpy(bad.b.data + k.at, &k.value, 4);
        fix_header(bad.b, k.fix_crc);
        Lib next;
        next.open();
        const ages_result rc = next.desc->state_load(next.ctx, bad.b.data, bad.b.size);
        if (rc != AGES_ERR_VERSION)
            fprintf(stderr, "AGES-FAIL %s: state_load returned %d, want AGES_ERR_VERSION\n", k.what, (int)rc), ++t_failures;
        after.b.clear();
        const ages_writer wr = { &after.b, bytes_write };
        T_CHECK_OK(next.desc->state_save(next.ctx, &wr));
        T_CHECK(after.b.size == 48 + 24 + 16); // empty and usable
        next.close();
    }
    // The old context still records, and its state is what it was.
    before.b.clear();
    const ages_writer wr_before = { &before.b, bytes_write };
    T_CHECK_OK(old_lib.desc->state_save(old_lib.ctx, &wr_before));
    T_CHECK(before.b.size == good.b.size && memcmp(before.b.data, good.b.data, (size_t)good.b.size) == 0);
    for (uint32_t f = 0; f < 10; ++f) s.step();
    s.finish();
    T_CHECK_OK(old_lib.api->destroy_recorder(old_lib.ctx, s.rec));
    old_lib.close();
}

int main() {
    identical(AGES_REPLAY_STORAGE_FILE_OPS, 0);
    identical(AGES_REPLAY_STORAGE_FILE_OPS, 6.0);
    identical(AGES_REPLAY_STORAGE_MEMORY_RING, 6.0);
    inside_frame_and_handles();
    corrupted();
    incompatible_format();
    T_CHECK(test_host_live_bytes() == 0);
    return t_finish("replay_state_rec");
}
