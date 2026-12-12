// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_codec.cpp - value codec, record apply and its rejections, frame envelope, keyframe
// image round trip (AGES own code, MIT).
#include "replay_codec.hpp"
#include "replay_frame.hpp"
#include "test_host.h"

using namespace ages::replay;

namespace {

uint64_t g_rng = 0x9e3779b97f4a7c15ull;
uint64_t rnd() {
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 7;
    g_rng ^= g_rng << 17;
    return g_rng;
}
uint32_t below(uint32_t n) { return (uint32_t)(rnd() % n); }

uint8_t g_prev[AGES_REPLAY_MAX_VAR_BYTES], g_cur[AGES_REPLAY_MAX_VAR_BYTES], g_dec[AGES_REPLAY_MAX_VAR_BYTES];

// cur = prev with a random edit: untouched, sparse flips, a run, or all new.
void mutate(uint32_t size) {
    for (uint32_t i = 0; i < size; ++i) g_cur[i] = g_prev[i];
    switch (below(5)) {
    case 0: break;
    case 1:
        for (uint32_t k = 0, n = 1 + below(8); k < n && size; ++k) g_cur[below(size)] ^= (uint8_t)(1 + below(255));
        break;
    case 2:
        if (size) {
            const uint32_t at = below(size), n = 1 + below(size - at);
            for (uint32_t i = at; i < at + n; ++i) g_cur[i] = (uint8_t)rnd();
        }
        break;
    case 3:
        for (uint32_t i = 0; i < size; i += 2 + below(4)) g_cur[i] = (uint8_t)rnd(); // fragmented
        break;
    default:
        for (uint32_t i = 0; i < size; ++i) g_cur[i] = (uint8_t)rnd();
    }
}

void test_fixed_values() {
    Buf out;
    out.host = test_host();
    for (uint32_t n = 0; n < 100000; ++n) {
        const uint32_t size = 1 + below(n % 50 == 0 ? 4096 : 64 << below(3));
        for (uint32_t i = 0; i < size; ++i) g_prev[i] = (uint8_t)rnd();
        mutate(size);
        out.clear();
        if (!encode_value(out, g_prev, g_cur, size)) { T_CHECK(false); break; }
        if (out.size > size + 1 || (out.data[0] == AGES_REPLAY_ENC_XOR_RLE && out.size >= size + 1)) { T_CHECK(false); break; }
        memcpy(g_dec, g_prev, size);
        Reader r(out.data, out.size);
        if (decode_value(r, g_dec, size) != AGES_OK || r.remaining() || memcmp(g_dec, g_cur, size)) { T_CHECK(false); break; }
    }
    // XOR_RLE is chosen when it is shorter, RAW when it is not.
    memset(g_prev, 7, 4096);
    memcpy(g_cur, g_prev, 4096);
    g_cur[100] ^= 1;
    out.clear();
    T_CHECK(encode_value(out, g_prev, g_cur, 4096));
    T_CHECK(out.data[0] == AGES_REPLAY_ENC_XOR_RLE && out.size < 16);
    for (uint32_t i = 0; i < 64; ++i) g_cur[i] = (uint8_t)(g_prev[i] ^ 0x55);
    out.clear();
    T_CHECK(encode_value(out, g_prev, g_cur, 64));
    T_CHECK(out.data[0] == AGES_REPLAY_ENC_RAW && out.size == 65);
    out.release();
}

void test_var_values() {
    Buf out, rec;
    out.host = rec.host = test_host();
    Image img;
    T_CHECK_OK(img.init(test_host(), 4, 0));
    ClassDef def;
    const ages_replay_channel_desc ch = { 1, AGES_REPLAY_CHANNEL_VARBYTES, AGES_REPLAY_MAX_VAR_BYTES, 0, 0, 0 };
    T_CHECK(make_class_def(&def, 1, "v", 1, &ch, 1));
    T_CHECK_OK(img.add_class(def, nullptr));
    const ages_replay_spawn s = { 5, 0, 0, 0 };
    T_CHECK_OK(img.spawn(0, s));

    uint32_t prev_len = 0;
    for (uint32_t n = 0; n < 3000; ++n) {
        const uint32_t len = n % 100 == 0 ? AGES_REPLAY_MAX_VAR_BYTES : below(n % 7 == 0 ? 65537 : 300);
        for (uint32_t i = prev_len; i < len; ++i) g_prev[i] = 0;
        mutate(len);
        rec.clear();
        const uint64_t at = record_begin(rec, AGES_REPLAY_REC_STATE);
        const uint8_t head[3] = { 0 /*oid*/, 0 /*flags*/, 1 /*mask*/ };
        rec.append(head, 3);
        T_CHECK(encode_var_value(rec, g_prev, prev_len, g_cur, len));
        T_CHECK(record_end(rec, at));
        Reader r(rec.data, rec.size);
        RecordView v = {};
        v.kind = r.u8();
        v.size = (uint32_t)r.uleb();
        v.payload = r.bytes(v.size);
        T_CHECK(v.payload && !r.remaining());
        uint32_t got = 0;
        if (apply_record(img, v, nullptr) != AGES_OK) { T_CHECK(false); break; }
        const uint8_t* p = img.get_var(0, 0, &got);
        if (got != len || memcmp(p, g_cur, len)) { T_CHECK(false); break; }
        memcpy(g_prev, g_cur, len);
        prev_len = len;
    }
    img.release();
    out.release();
    rec.release();
}

// ---- apply_record rejections ------------------------------------------------

struct Fixture {
    Image img;
    Buf buf;
    Fixture() {
        buf.host = test_host();
        T_CHECK_OK(img.init(test_host(), 8, 0));
        const ages_replay_channel_desc ch[2] = {
            { 1, AGES_REPLAY_CHANNEL_BYTES, 8, 0, 0, 0 }, { 2, AGES_REPLAY_CHANNEL_VARBYTES, 16, 0, 0, 0 } };
        ClassDef def;
        T_CHECK(make_class_def(&def, 42, "c", 1, ch, 2));
        T_CHECK_OK(img.add_class(def, nullptr));
        const ages_replay_spawn s = { 100, 0, 0, 7 };
        T_CHECK_OK(img.spawn(1, s));
    }
    ~Fixture() {
        img.release();
        buf.release();
    }
    ages_result apply(uint8_t kind, const void* payload, uint32_t size) {
        const RecordView v = { kind, (const uint8_t*)payload, size };
        return apply_record(img, v, nullptr);
    }
};

struct Bytes {
    uint8_t b[256];
    uint32_t n = 0;
    Bytes& u8(uint8_t v) { b[n++] = v; return *this; }
    Bytes& u32(uint32_t v) { memcpy(b + n, &v, 4); n += 4; return *this; }
    Bytes& u64(uint64_t v) { memcpy(b + n, &v, 8); n += 8; return *this; }
};

void test_rejections() {
    Fixture f;
    const ages_result bad = AGES_ERR_CORRUPT_DATA;
    // 1 mask bit beyond the class
    T_CHECK(f.apply(AGES_REPLAY_REC_STATE, Bytes().u8(1).u8(0).u8(4).b, 3) == bad);
    // 2..4 STATE / DESPAWN / EVENT of an oid that is not live
    T_CHECK(f.apply(AGES_REPLAY_REC_STATE, Bytes().u8(2).u8(0).u8(0).b, 3) == bad);
    T_CHECK(f.apply(AGES_REPLAY_REC_DESPAWN, Bytes().u8(2).b, 1) == bad);
    { Bytes e; e.u8(3).u32(9).u8(0).u8(0); T_CHECK(f.apply(AGES_REPLAY_REC_EVENT, e.b, e.n) == bad); }
    // 5..9 duplicate slot, duplicate key, zero key, oid past the cap, unknown class
    auto spawn = [&](uint8_t oid, uint64_t key, uint8_t cls) {
        Bytes s;
        s.u8(oid).u64(key).u64(0).u8(cls).u8(0);
        return f.apply(AGES_REPLAY_REC_SPAWN, s.b, s.n);
    };
    T_CHECK(spawn(1, 200, 0) == bad);
    T_CHECK(spawn(2, 100, 0) == bad);
    T_CHECK(spawn(2, 0, 0) == bad);
    T_CHECK(spawn(8, 200, 0) == bad);
    T_CHECK(spawn(2, 200, 1) == bad);
    // 10 class index gap, 11 redefinition with other channels
    auto cls = [&](uint8_t index, uint8_t count, uint8_t kind, uint8_t size, uint8_t interp) {
        Bytes c;
        c.u8(index).u64(9).u8(0).u8(count);
        for (uint8_t i = 0; i < count && i < 4; ++i) c.u32(10u + i).u8(kind).u8(size).u8(interp);
        return f.apply(AGES_REPLAY_REC_CLASS, c.b, c.n);
    };
    T_CHECK(cls(2, 1, 2, 8, 0) == bad);
    T_CHECK(cls(0, 1, 2, 8, 0) == bad);
    // 12 too many channels, 13 bad kind, 14 bad size, 15 interp not valid for the kind
    T_CHECK(cls(1, 33, 2, 8, 0) == bad);
    T_CHECK(cls(1, 1, 4, 8, 0) == bad);
    T_CHECK(cls(1, 1, 1, 47, 0) == bad);
    T_CHECK(cls(1, 1, 2, 6, 2) == bad);
    // 16 LEB overflow (11 bytes)
    { Bytes o; for (int i = 0; i < 11; ++i) o.u8(0xff); T_CHECK(f.apply(AGES_REPLAY_REC_DESPAWN, o.b, o.n) == bad); }
    // 17 payload overrun, 18 trailing bytes
    T_CHECK(f.apply(AGES_REPLAY_REC_STATE, Bytes().u8(1).u8(0).u8(1).u8(AGES_REPLAY_ENC_RAW).u32(1).b, 8) == bad);
    T_CHECK(f.apply(AGES_REPLAY_REC_DESPAWN, Bytes().u8(1).u8(0).b, 2) == bad);
    // 19 VARBYTES longer than the channel, 20 unknown encoding
    T_CHECK(f.apply(AGES_REPLAY_REC_STATE, Bytes().u8(1).u8(0).u8(2).u8(AGES_REPLAY_ENC_RAW).u8(17).b, 5) == bad);
    T_CHECK(f.apply(AGES_REPLAY_REC_STATE, Bytes().u8(1).u8(0).u8(1).u8(9).u64(0).b, 12) == bad);
    // 21 XOR_RLE runs past the value, 22 XOR_RLE pair that makes no progress
    T_CHECK(f.apply(AGES_REPLAY_REC_STATE, Bytes().u8(1).u8(0).u8(1).u8(AGES_REPLAY_ENC_XOR_RLE).u8(9).u8(0).b, 6) == bad);
    T_CHECK(f.apply(AGES_REPLAY_REC_STATE, Bytes().u8(1).u8(0).u8(1).u8(AGES_REPLAY_ENC_XOR_RLE).u8(0).u8(0).b, 6) == bad);
    // 23 event larger than the limit
    { Bytes e; e.u8(0).u32(1).u8(0).u8(0x81).u8(0x80).u8(0x04); T_CHECK(f.apply(AGES_REPLAY_REC_EVENT, e.b, e.n) == bad); }
    // The good forms are accepted, and unknown kinds are skipped.
    T_CHECK_OK(f.apply(200, "x", 1));
    T_CHECK_OK(f.apply(AGES_REPLAY_REC_STATE, Bytes().u8(1).u8(1).u8(1).u8(AGES_REPLAY_ENC_RAW).u64(5).b, 12));
    T_CHECK(f.img.slots[1].written_mask == 1);
    T_CHECK(spawn(2, 200, 0) == AGES_OK);
    T_CHECK_OK(f.apply(AGES_REPLAY_REC_DESPAWN, Bytes().u8(2).b, 1));
    T_CHECK(f.img.live_count == 1);
}

void test_frames() {
    Buf buf;
    buf.host = test_host();
    FrameEnvelope env;
    T_CHECK(begin_frame_envelope(buf, &env, 0, 1000, 1));
    T_CHECK(write_despawn_record(buf, 3));
    T_CHECK(write_segment_record(buf, 1, "map", 3));
    T_CHECK(end_frame_envelope(buf, env, 2));
    T_CHECK(begin_frame_envelope(buf, &env, 1, 2000, 2));
    T_CHECK(end_frame_envelope(buf, env, 0));

    FrameIterator it(buf.data, buf.size, 1000, 2000);
    FrameHeaderView f = {};
    T_CHECK_OK(it.next(&f));
    T_CHECK(f.h.time_us == 1000 && f.h.record_count == 2);
    RecordIterator ri(f);
    RecordView rv = {};
    T_CHECK_OK(ri.next(&rv));
    T_CHECK(rv.kind == AGES_REPLAY_REC_DESPAWN && rv.size == 1 && rv.payload[0] == 3);
    T_CHECK_OK(ri.next(&rv));
    T_CHECK(rv.kind == AGES_REPLAY_REC_SEGMENT);
    T_CHECK(ri.next(&rv) == AGES_ERR_NOT_FOUND);
    T_CHECK_OK(it.next(&f));
    T_CHECK(it.next(&f) == AGES_ERR_NOT_FOUND);

    // Out of the chunk's time range, truncated, wrong record count.
    FrameIterator late(buf.data, buf.size, 1000, 1999);
    T_CHECK_OK(late.next(&f));
    T_CHECK(late.next(&f) == AGES_ERR_CORRUPT_DATA);
    FrameIterator cut(buf.data, buf.size - 1, 1000, 2000);
    T_CHECK_OK(cut.next(&f));
    T_CHECK(cut.next(&f) == AGES_ERR_CORRUPT_DATA);
    FrameIterator again(buf.data, buf.size, 1000, 2000);
    T_CHECK_OK(again.next(&f));
    f.h.record_count = 1;
    RecordIterator fewer(f);
    T_CHECK_OK(fewer.next(&rv));
    T_CHECK(fewer.next(&rv) == AGES_ERR_CORRUPT_DATA);
    buf.release();
}

void test_keyframe_image() {
    Fixture a;
    Image b;
    T_CHECK_OK(b.init(test_host(), 8, 0));
    memset(a.img.value(1, 0), 3, 8);
    T_CHECK_OK(a.img.set_var(1, 1, "hello", 5));
    a.img.slots[1].written_mask = 3;
    ages_replay_keyframe_prefix p = {}, got = {};
    p.keyframe_index = 4;
    p.time_us = 99;
    T_CHECK_OK(write_keyframe(a.img, AGES_REPLAY_KEYF_FULL, p, 2, "seg", a.buf));
    T_CHECK_OK(apply_keyframe(b, a.buf.data, a.buf.size, &got, nullptr));
    uint32_t len = 0;
    T_CHECK(got.keyframe_index == 4 && got.kind == AGES_REPLAY_KEYF_FULL && b.live_count == 1 && b.is_live(1));
    T_CHECK(b.slots[1].key == 100 && b.slots[1].owner == 7 && b.value(1, 0)[7] == 3);
    T_CHECK(memcmp(b.get_var(1, 1, &len), "hello", 5) == 0 && len == 5);
    // Every truncation fails cleanly.
    for (uint64_t n = 0; n < a.buf.size; ++n)
        if (apply_keyframe(b, a.buf.data, n, nullptr, nullptr) != AGES_ERR_CORRUPT_DATA) { T_CHECK(false); break; }
    // A tiny budget is an error, not an allocation.
    Image poor;
    T_CHECK_OK(poor.init(test_host(), 8, 64));
    T_CHECK(apply_keyframe(poor, a.buf.data, a.buf.size, nullptr, nullptr) == AGES_ERR_OUT_OF_MEMORY);
    poor.release();
    b.release();
}

} // namespace

int main() {
    test_fixed_values();
    test_var_values();
    test_rejections();
    test_frames();
    test_keyframe_image();
    T_CHECK(test_host_live_bytes() == 0);
    return t_finish("replay_codec");
}
