// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// fuzz_container.cpp - reader, inspect and recover on hostile bytes (AGES own code, MIT).
#include "replay_test_util.hpp"

using namespace rt;

namespace {

#define FUZZ_CHECK(c) do { if (!(c)) { fprintf(stderr, "fuzz invariant failed: %s\n", #c); __builtin_trap(); } } while (0)

// Recomputes the CRCs, so mutations get past the checksums to the checks behind them.
void repair(Buf& f) {
    if (f.size < 256) return;
    uint32_t c = crc32(f.data, 200);
    memcpy(f.data + 200, &c, 4);
    for (uint64_t at = 256; at + 40 <= f.size;) {
        ages_replay_chunk_header h;
        memcpy(&h, f.data + at, sizeof h);
        if (h.disk_size > f.size - at - 40) break;
        h.crc32 = crc32(f.data + at + 40, h.disk_size);
        memcpy(f.data + at, &h, sizeof h);
        at += 40 + pad8(h.disk_size);
    }
}

void use(ContainerReader& rd) {
    Buf out;
    out.host = test_host();
    const uint32_t n = rd.chunks.count();
    for (uint32_t i = 0; i < n && i < 2048; ++i)
        if (rd.load_chunk(i, out) == AGES_OK && rd.chunks[i].type == AGES_REPLAY_CHUNK_MARK) {
            MarkerView v;
            marker_parse(out.data, out.size, &v);
        }
    for (uint64_t t = 0; t < 4000000; t += 400000) {
        const int32_t k = rd.keyframe_at_or_before(t), d = rd.data_chunk_for(t);
        FUZZ_CHECK(k < (int32_t)rd.keyframes.count() && d < (int32_t)n);
    }
    rd.refresh();
    out.release();
}

void run(const uint8_t* data, uint64_t size) {
    for (int known = 0; known < 2; ++known) {
        MemSource src(data, size);
        src.size_known = known != 0;
        ContainerReader rd;
        if (rd.open(test_host(), &src) == AGES_OK) use(rd);
        rd.release();
    }
    ages_replay_info info{};
    info.size = sizeof info;
    inspect_file(test_host(), data, size, &info);

    Buf out;
    const ages_writer w = writer_to(out);
    if (recover_file(test_host(), data, size, &w) == AGES_OK) {
        // whatever recover() writes must open and load completely
        const ages_result r = open_all(out.data, out.size);
        FUZZ_CHECK(r == AGES_OK || r == AGES_ERR_OUT_OF_MEMORY);
    }
    out.release();
}

struct NullSink final : ByteSink {
    ages_result append(uint64_t, const void*, uint64_t) override { return AGES_OK; }
    ages_result patch(uint64_t, const void*, uint64_t) override { return AGES_OK; }
};

// The hot-swap state loaders of the container classes, and what they allow afterwards.
void run_state(const uint8_t* data, uint64_t size) {
    {
        OpQueue q;
        q.init(test_host());
        Reader r(data, size);
        if (q.load_state(r) == AGES_OK) {
            uint32_t n = 0;
            q.drain(nullptr, 0, &n);
        }
        q.release();
    }
    {
        NullSink sink;
        ContainerWriter w;
        Reader r(data, size);
        if (w.load_state(test_host(), &sink, r) == AGES_OK) {
            set_marker(w, "a", "g", 1, "x", 1);
            set_marker(w, "kill", "kills", 2, "longer payload than before", 26);
            w.write_chunk(AGES_REPLAY_CHUNK_DATA, "d", 1, ~0ull >> 1, ~0ull >> 1, 3, false, nullptr);
            w.finalize(1);
        }
        w.release();
    }
    {
        MemoryStore s;
        s.init(test_host());
        Reader r(data, size);
        if (s.load_state(r) == AGES_OK) {
            Buf out;
            const ages_writer wr = writer_to(out);
            s.snapshot(0, ~0ull, &wr);
            ContainerReader rd;
            if (rd.open_store(test_host(), &s) == AGES_OK) use(rd);
            rd.release();
            s.trim(~0ull);
            out.release();
        }
        s.release();
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size > (1u << 18)) return 0;
    // An exact-size copy, so the sanitizer catches any read past the input.
    uint8_t* copy = static_cast<uint8_t*>(malloc(size ? size : 1));
    if (!copy) return 0;
    if (size) memcpy(copy, data, size);
    run(copy, size);
    run_state(copy, size);
    Buf fixed;
    fixed.host = test_host();
    if (fixed.append(data, size)) {
        repair(fixed);
        run(fixed.data, fixed.size);
    }
    fixed.release();
    free(copy);
    FUZZ_CHECK(test_host_live_bytes() == 0);
    return 0;
}
