// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_snapshot.cpp - clips saved by a real recorder: every keyframe and frame in them matches
// the shadow world, they can be sought, and inspect() counts their classes (AGES own code, MIT).
#include "replay_session.hpp"

using namespace rt;

namespace {

constexpr uint32_t kFrames = 40 * 30; // 30 Hz

ages_replay_info inspect_of(const Buf& file) {
    ages_replay_info i = {};
    i.size = sizeof i;
    T_CHECK_OK(inspect_file(test_host(), file.data, file.size, &i));
    return i;
}

// Keyframes every 2 s, a 20 s window, a clip of [25 s, 35 s].
void test_clip(uint32_t storage, uint32_t flags) {
    Lib lib;
    lib.open();
    {
        Config c;
        c.storage = storage;
        c.flags = flags;
        c.ring_seconds = 20.0;
        c.objects = 50;
        Session s(lib, c);
        s.create();
        for (uint32_t f = 0; f < kFrames; ++f) {
            s.step();
            if (storage == AGES_REPLAY_STORAGE_FILE_OPS && f % 3 == 0) s.drain();
        }
        Bytes clip;
        const ages_writer out = { &clip.b, bytes_write };
        T_CHECK_OK(lib.api->snapshot(lib.ctx, s.rec, 25.0, 35.0, &out));
        const bool delta = storage == AGES_REPLAY_STORAGE_FILE_OPS;

        const Decoded d = decode(clip.b.data, clip.b.size, s.frames);
        T_CHECK(d.ok);
        // A FULL keyframe is at most 8 s old (every 4th of 2 s), so the clip has at least
        // those of 26, 28, ... 34 s besides its first.
        T_CHECK(d.keyframes >= 6 && d.first_us <= 25000000 && d.last_us >= 35000000 && d.last_us < 37000000);
        T_CHECK(delta ? d.longest_chain > 1 && d.full >= 2 : d.full == d.keyframes);

        const ages_replay_info i = inspect_of(clip.b);
        T_CHECK(i.keyframe_count == d.keyframes && i.class_count == 2 && s.classes == 2);

        // A reader opens it (validating every keyframe prefix) and can seek inside it.
        struct Source final : ByteSource {
            const Buf* file = nullptr;
            ages_result get(uint64_t offset, uint64_t n, uint32_t, const uint8_t** p) override {
                if (offset > file->size || n > file->size - offset) return AGES_ERR_NOT_FOUND;
                *p = file->data + offset;
                return AGES_OK;
            }
            uint64_t known_size() const override { return file->size; }
        } source;
        source.file = &clip.b;
        ContainerReader rd;
        T_CHECK_OK(rd.open(test_host(), &source));
        const int32_t k = rd.keyframe_at_or_before(33000000);
        T_CHECK(k > 0 && rd.keyframes[(uint32_t)k].prefix.time_us > 30000000);
        rd.release();
        T_CHECK_OK(lib.api->destroy_recorder(lib.ctx, s.rec));
    }
    lib.close();
}

// A class registered after the newest keyframe is only in a CLASS record of the stream.
void test_late_class() {
    Lib lib;
    lib.open();
    {
        Config c;
        c.storage = AGES_REPLAY_STORAGE_MEMORY_RING;
        c.ring_seconds = 20.0;
        c.objects = 10;
        c.extras = false;
        Session s(lib, c);
        s.create();
        for (uint32_t f = 0; f < 70; ++f) s.step(); // keyframes at frames 0 and 60
        Bytes before, after;
        const ages_writer wb = { &before.b, bytes_write }, wa = { &after.b, bytes_write };
        T_CHECK_OK(lib.api->snapshot(lib.ctx, s.rec, 0, 100, &wb));
        s.register_class(1);
        for (uint32_t f = 0; f < 3; ++f) s.step();
        T_CHECK_OK(lib.api->snapshot(lib.ctx, s.rec, 0, 100, &wa));
        T_CHECK(inspect_of(before.b).class_count == 1);
        T_CHECK(inspect_of(after.b).class_count == 2 && inspect_of(after.b).keyframe_count == 2);
        T_CHECK_OK(lib.api->destroy_recorder(lib.ctx, s.rec));
    }
    lib.close();
}

} // namespace

int main() {
    test_clip(AGES_REPLAY_STORAGE_MEMORY_RING, 0);
    test_clip(AGES_REPLAY_STORAGE_FILE_OPS, AGES_REPLAY_RECF_DELTA_KEYFRAMES);
    test_late_class();
    T_CHECK(test_host_live_bytes() == 0);
    return t_finish("test_snapshot");
}
