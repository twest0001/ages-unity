// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_test_util.hpp - shared helpers of the container tests (AGES own code, MIT).
#ifndef AGES_REPLAY_TEST_UTIL_HPP
#define AGES_REPLAY_TEST_UTIL_HPP

#include "replay_container.hpp"
#include "test_host.h"

#include <stdlib.h>

namespace rt {

using namespace ages::replay;

// A "file" in memory: applies append and patch like a host applies write ops.
struct FileSink final : ByteSink {
    Buf file;
    FileSink() { file.host = test_host(); }
    ~FileSink() { file.release(); }
    ages_result append(uint64_t offset, const void* data, uint64_t size) override {
        if (offset != file.size) return AGES_ERR_INVALID_ARG;
        return file.append(data, size) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    }
    ages_result patch(uint64_t offset, const void* data, uint64_t size) override {
        if (offset + size > file.size) return AGES_ERR_INVALID_ARG;
        memcpy(file.data + offset, data, size);
        return AGES_OK;
    }
};

struct MemSource final : ByteSource {
    const uint8_t* data = nullptr;
    uint64_t size = 0;
    bool size_known = true;
    MemSource() = default;
    MemSource(const void* d, uint64_t n) : data((const uint8_t*)d), size(n) {}
    ages_result get(uint64_t offset, uint64_t n, uint32_t, const uint8_t** out) override {
        if (offset > size || n > size - offset) return AGES_ERR_NOT_FOUND;
        *out = data + offset;
        return AGES_OK;
    }
    uint64_t known_size() const override { return size_known ? size : 0; }
};

// ages_writer into a Buf.
inline ages_result AGES_CALL buf_write(void* user, const void* data, uint64_t size) {
    return static_cast<Buf*>(user)->append(data, size) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}
inline ages_writer writer_to(Buf& b) {
    b.host = test_host();
    return ages_writer{&b, buf_write};
}

struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 1) {}
    uint32_t next() {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return (uint32_t)(s >> 16);
    }
    uint32_t below(uint32_t n) { return next() % n; }
};

inline void fill(Buf& b, uint64_t size, bool compressible, Rng& rng) {
    b.host = test_host();
    b.clear();
    T_CHECK(b.resize(size));
    const uint32_t k = rng.next();
    for (uint64_t i = 0; i < size; ++i)
        b.data[i] = compressible ? (uint8_t)((i / 16 + k) % 11) : (uint8_t)rng.next();
}

inline ages_replay_file_summary test_summary() {
    ages_replay_file_summary s{};
    s.game_protocol = 7;
    s.created_unix_ms = 1700000000000ull;
    for (int i = 0; i < 16; ++i) s.guid[i] = (uint8_t)(i + 1);
    memcpy(s.friendly_name, "match", 6);
    return s;
}

inline ages_result begin_file(ContainerWriter& w, ByteSink& sink) {
    ages_replay_head_fixed head{};
    head.tick_rate = 60;
    head.game_protocol = 7;
    head.keyframe_interval_s = 5.0;
    head.chunk_interval_s = 1.0;
    head.created_unix_ms = 1700000000000ull;
    head.space = *test_host()->space;
    const char* strings[4] = {"match", "1.2.3", "map", "arena"};
    const uint32_t lens[4] = {5, 5, 3, 5};
    return w.begin(test_host(), &sink, test_summary(), head, strings, lens, 4);
}

// Writes a keyframe as the recorder does: prefix + body, before the DATA chunk that follows.
inline ages_result write_keyf(ContainerWriter& w, uint32_t index, uint32_t kind, uint32_t base, uint64_t t_us,
                              const Buf& body, bool no_compress, Buf& scratch) {
    ages_replay_keyframe_prefix p{index, kind, base, w.next_seq + 1, t_us, 0};
    scratch.host = test_host();
    scratch.clear();
    if (!scratch.append(&p, sizeof p) || !scratch.append(body.data, body.size)) return AGES_ERR_OUT_OF_MEMORY;
    return w.write_chunk(AGES_REPLAY_CHUNK_KEYF, scratch.data, scratch.size, t_us, t_us, 3, no_compress, nullptr);
}

inline ages_result set_marker(ContainerWriter& w, const char* name, const char* group, uint64_t t_us,
                              const void* data, uint64_t size) {
    ages_replay_marker_prefix p{};
    p.name_len = (uint32_t)strlen(name);
    p.group_len = (uint32_t)strlen(group);
    p.meta_len = 1;
    p.time_start_us = p.time_end_us = t_us;
    p.data_size = size;
    return w.set_marker(p, name, group, "m", data, 3);
}

// Opens and loads every chunk (twice the KEYF/MARK ones): the first error, or AGES_OK.
inline ages_result open_all(const void* data, uint64_t size) {
    MemSource src(data, size);
    ContainerReader rd;
    ages_result r = rd.open(test_host(), &src);
    Buf out;
    out.host = test_host();
    for (uint32_t i = 0; r == AGES_OK && i < rd.chunks.count(); ++i) r = rd.load_chunk(i, out);
    out.release();
    rd.release();
    return r;
}

// Writes a seed file for the fuzzers when AGES_REPLAY_WRITE_CORPUS is set.
inline void save_corpus(const char* name, const Buf& file) {
    if (!getenv("AGES_REPLAY_WRITE_CORPUS")) return;
    char path[256];
    snprintf(path, sizeof path, "corpus/container/%s", name); // tests run in tests/
    T_CHECK_OK(test_host()->write_file(nullptr, path, file.data, file.size));
}

// A small valid recording: HEAD, KEYF(full), DATA, MARK, KEYF(delta), DATA, MARK(set twice), INDX.
inline void small_file(FileSink& sink, bool finalize, bool no_compress) {
    Rng rng(5);
    ContainerWriter w;
    Buf body, data, scratch;
    T_CHECK_OK(begin_file(w, sink));
    fill(body, 600, true, rng);
    T_CHECK_OK(write_keyf(w, 0, AGES_REPLAY_KEYF_FULL, 0, 0, body, no_compress, scratch));
    fill(data, 2000, true, rng);
    T_CHECK_OK(w.write_chunk(AGES_REPLAY_CHUNK_DATA, data.data, data.size, 0, 1000000, 3, no_compress, nullptr));
    T_CHECK_OK(set_marker(w, "kill", "kills", 500000, "ab", 2));
    T_CHECK_OK(write_keyf(w, 1, AGES_REPLAY_KEYF_DELTA, 0, 1000000, body, no_compress, scratch));
    fill(data, 700, false, rng);
    T_CHECK_OK(w.write_chunk(AGES_REPLAY_CHUNK_DATA, data.data, data.size, 1000000, 2000000, 3, no_compress, nullptr));
    fill(body, 400, true, rng);
    T_CHECK_OK(set_marker(w, "round", "rounds", 1500000, body.data, 8));
    T_CHECK_OK(set_marker(w, "kill", "kills", 1600000, body.data, body.size)); // grows: VOID + append
    T_CHECK_OK(w.add_segment(0, "lobby"));
    T_CHECK_OK(w.update_summary(2000000, 2700));
    if (finalize) T_CHECK_OK(w.finalize(2000000));
    body.release();
    data.release();
    scratch.release();
    w.release();
}

} // namespace rt

#endif
