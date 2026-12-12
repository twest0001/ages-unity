// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_recorder.cpp - record a churning world, decode the file, compare every frame and every
// keyframe with a shadow copy; also the size figure and the memory budget (AGES own code).
#include "replay_session.hpp"

#include <stdlib.h>

using namespace rt;

static void test_session() {
    Lib lib;
    lib.open();
    {
        Config c;
        c.keyframe_interval_s = 10.0;
        c.full_every = 6;
        Session s(lib, c);
        s.create();
        for (uint32_t f = 0; f < 120 * 30; ++f) {
            s.step();
            if (f % 3 == 0) s.drain();
        }
        s.finish();
        const Decoded d = decode(s.file.b.data, s.file.b.size, s.frames);
        T_CHECK(d.ok && d.frames == 120 * 30);
        T_CHECK(d.keyframes >= 12 && d.full >= 2 && d.longest_chain <= 6);
        T_CHECK(d.markers == 2); // replaced markers are VOID
        ages_replay_recorder_stats st = {};
        st.size = sizeof st;
        T_CHECK_OK(lib.api->get_recorder_stats(lib.ctx, s.rec, &st));
        T_CHECK(st.frame_count == 3600 && st.keyframe_count == d.keyframes && st.live_objects == s.objs.size());
        T_CHECK(st.file_bytes == s.file.b.size && !st.pending_op_bytes);
        printf("size: %.2f MB/min on disk, %.2f MB/min before compression\n",
               (double)s.file.b.size / 2.0 / 1e6, (double)d.mem_bytes / 2.0 / 1e6);
        if (const char* path = getenv("AGES_REPLAY_DUMP")) {
            FILE* f = fopen(path, "wb");
            if (f) { fwrite(s.file.b.data, 1, (size_t)s.file.b.size, f); fclose(f); }
        }
        // Finalized: no more frames.
        T_CHECK(lib.api->begin_frame(lib.ctx, s.rec, 200.0, 0) == AGES_ERR_STATE);
        T_CHECK(lib.api->finalize(lib.ctx, s.rec) == AGES_ERR_STATE);
        T_CHECK_OK(lib.api->destroy_recorder(lib.ctx, s.rec));
    }
    lib.close();
}

static void test_arguments_and_budget() {
    Lib lib;
    lib.open();
    {
        Config c;
        c.extras = false;
        c.objects = 10;
        Session s(lib, c);
        s.create();
        const ages_replay_api* api = lib.api;
        const ages_replay_recorder rec = s.rec;
        uint32_t slot = 0, jobs = 0;
        const ages_replay_spawn a = { 1, 0, 0, 0 }, zero = { 0, 0, 0, 0 }, bad_class = { 2, 0, 5, 0 };
        T_CHECK(api->spawn(lib.ctx, rec, &a, 1, &slot) == AGES_ERR_STATE); // outside a frame
        T_CHECK_OK(api->begin_frame(lib.ctx, rec, 1.0, 1));
        T_CHECK(api->begin_frame(lib.ctx, rec, 1.0, 1) == AGES_ERR_STATE);
        T_CHECK(api->spawn(lib.ctx, rec, &zero, 1, &slot) == AGES_ERR_INVALID_ARG);
        T_CHECK(api->spawn(lib.ctx, rec, &bad_class, 1, &slot) == AGES_ERR_INVALID_ARG);
        const ages_replay_spawn twice[2] = { { 7, 0, 0, 0 }, { 7, 0, 0, 0 } };
        uint32_t two[2];
        T_CHECK(api->spawn(lib.ctx, rec, twice, 2, two) == AGES_ERR_INVALID_ARG);
        T_CHECK_OK(api->spawn(lib.ctx, rec, &a, 1, &slot));
        T_CHECK(api->spawn(lib.ctx, rec, &a, 1, &slot) == AGES_ERR_INVALID_ARG);
        const uint64_t unknown[2] = { 1, 99 };
        T_CHECK(api->despawn(lib.ctx, rec, unknown, 2) == AGES_ERR_NOT_FOUND);
        const ages_replay_event ev = { 99, nullptr, 1, 0, 0, 0 };
        T_CHECK(api->add_events(lib.ctx, rec, &ev, 1) == AGES_ERR_NOT_FOUND);
        const uint32_t wrong = 5;
        uint8_t value[48] = { 0 };
        ages_replay_channel_write w = {};
        w.slots = &wrong;
        w.values.data = value;
        w.values.count = 1;
        w.values.stride = 48;
        T_CHECK(api->write_channel(lib.ctx, rec, &w) == AGES_ERR_INVALID_ARG);
        T_CHECK(api->commit_frame(lib.ctx, rec) == AGES_ERR_STATE);
        T_CHECK(api->encode_range(lib.ctx, rec, 0, 1, 0) == AGES_ERR_STATE);
        T_CHECK_OK(api->end_frame(lib.ctx, rec, 0, &jobs));
        T_CHECK(jobs == 1);
        T_CHECK(api->commit_frame(lib.ctx, rec) == AGES_ERR_STATE); // range not encoded
        T_CHECK(api->encode_range(lib.ctx, rec, 0, 2, 0) == AGES_ERR_INVALID_ARG);
        T_CHECK_OK(api->encode_range(lib.ctx, rec, 0, 1, 0));
        T_CHECK_OK(api->encode_range(lib.ctx, rec, 0, 1, 0)); // a repeat changes nothing
        T_CHECK_OK(api->commit_frame(lib.ctx, rec));
        T_CHECK(api->begin_frame(lib.ctx, rec, 0.5, 2) == AGES_ERR_INVALID_ARG); // time went back
        T_CHECK(api->snapshot(lib.ctx, rec, 0, 1, nullptr) == AGES_ERR_INVALID_ARG);
        Bytes out;
        const ages_writer wr = { &out.b, bytes_write };
        T_CHECK(api->snapshot(lib.ctx, rec, 0, 1, &wr) == AGES_ERR_STATE); // nothing retained
        T_CHECK_OK(api->destroy_recorder(lib.ctx, rec));

        // A budget refuses a batch as a whole, and a full op queue delays the frame; the
        // recorder stays usable and the file stays correct.
        ages_replay_recorder_desc d = {};
        d.size = sizeof d;
        d.version = 1;
        d.storage = AGES_REPLAY_STORAGE_FILE_OPS;
        d.memory_budget_bytes = 400 * 1024;
        ages_replay_recorder small;
        T_CHECK_OK(api->create_recorder(lib.ctx, &d, &small));
        Config c2;
        c2.extras = false;
        Session big(lib, c2);
        big.rec = small;
        big.register_class(0);
        T_CHECK_OK(api->begin_frame(lib.ctx, small, 0.0, 0));
        ages_replay_spawn many[2000];
        uint32_t slots[2000];
        for (uint32_t i = 0; i < 2000; ++i) many[i] = { i + 1, 0, 0, 0 };
        T_CHECK(api->spawn(lib.ctx, small, many, 2000, slots) == AGES_ERR_OUT_OF_MEMORY);
        ages_replay_recorder_stats st = {};
        st.size = sizeof st;
        T_CHECK_OK(api->get_recorder_stats(lib.ctx, small, &st));
        T_CHECK(st.live_objects == 0);
        T_CHECK_OK(api->spawn(lib.ctx, small, many, 100, slots));
        T_CHECK_OK(api->end_frame(lib.ctx, small, AGES_REPLAY_ENDF_INLINE, &jobs));
        T_CHECK_OK(api->destroy_recorder(lib.ctx, small));

        // Undrained ops: with a long run the budget is hit, draining recovers.
        d.memory_budget_bytes = 2 << 20;
        Session full(lib, c2);
        full.cfg.objects = 200;
        T_CHECK_OK(api->create_recorder(lib.ctx, &d, &full.rec));
        full.register_class(0);
        uint32_t refused = 0, delayed = 0;
        for (uint32_t f = 0; f < 3000; ++f) {
            T_CHECK_OK(api->begin_frame(lib.ctx, full.rec, f / 30.0, f));
            if (f == 0) full.spawn(200);
            Vec<uint32_t> all;
            for (uint32_t i = 0; i < full.objs.size(); ++i) {
                for (uint32_t k = 0; k < kBytes; ++k) full.objs[i].bytes[k] = (uint8_t)full.rng.next();
                all.push(i);
            }
            full.write(0, 1, all, false);
            const ages_result rc = api->end_frame(lib.ctx, full.rec, AGES_REPLAY_ENDF_INLINE, &jobs);
            if (rc == AGES_ERR_OUT_OF_MEMORY) {
                ++refused;
                full.drain();
                continue;
            }
            T_CHECK_OK(rc);
            delayed += refused ? 1u : 0u;
        }
        T_CHECK(refused > 0 && delayed > 0);
        T_CHECK_OK(api->finalize(lib.ctx, full.rec));
        full.drain();
        // The refused frames are absent; what is there decodes (values are checked above).
        Image img;
        T_CHECK_OK(img.init(test_host(), kMaxObjects, 0));
        uint32_t frames = 0;
        for (uint64_t at = 256; at + 40 <= full.file.b.size;) {
            ages_replay_chunk_header h;
            memcpy(&h, full.file.b.data + at, sizeof h);
            if (h.type == AGES_REPLAY_CHUNK_DATA) {
                Buf plain;
                plain.host = test_host();
                if (h.flags & AGES_REPLAY_CHUNKF_ZSTD)
                    T_CHECK_OK(zdecompress(test_host(), full.file.b.data + at + 40, h.disk_size, h.mem_size, plain));
                else
                    plain.append(full.file.b.data + at + 40, h.disk_size);
                FrameIterator it(plain.data, plain.size, h.time_start_us, h.time_end_us);
                FrameHeaderView fv;
                while (it.next(&fv) == AGES_OK) {
                    RecordIterator ri(fv);
                    RecordView rv;
                    while (ri.next(&rv) == AGES_OK) T_CHECK_OK(apply_record(img, rv, nullptr));
                    ++frames;
                }
                plain.release();
            }
            at += (40 + h.disk_size + 7) & ~7ull;
        }
        T_CHECK(frames + refused == 3000 && img.live_count == 200);
        img.release();
        T_CHECK_OK(api->destroy_recorder(lib.ctx, full.rec));

        // Allocation failures anywhere leave no crash and no leak.
        for (int64_t n = 0; n < 60; ++n) {
            test_host_fail_alloc_after(n);
            ages_replay_recorder r;
            if (api->create_recorder(lib.ctx, &d, &r) == AGES_OK) {
                const ages_replay_class_desc cd = { sizeof cd, 1, 1, "c", nullptr, 0, 0 };
                uint32_t index = 0, sl = 0;
                api->register_class(lib.ctx, r, &cd, &index);
                api->begin_frame(lib.ctx, r, 0, 0);
                api->spawn(lib.ctx, r, &a, 1, &sl);
                const ages_replay_event e2 = { 0, "x", 1, 1, 0, 0 };
                api->add_events(lib.ctx, r, &e2, 1);
                api->end_frame(lib.ctx, r, AGES_REPLAY_ENDF_INLINE, &jobs);
                api->destroy_recorder(lib.ctx, r);
            }
            test_host_fail_alloc_after(-1);
        }
    }
    lib.close();
}

int main() {
    test_session();
    test_arguments_and_budget();
    T_CHECK(test_host_live_bytes() == 0);
    return t_finish("replay_recorder");
}
