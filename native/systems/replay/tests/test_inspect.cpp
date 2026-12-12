// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_inspect.cpp - inspect() and recover() (AGES own code, MIT).
#include "replay_test_util.hpp"

using namespace rt;

namespace {

ages_replay_info info_of(const void* data, uint64_t size, ages_result want = AGES_OK) {
    ages_replay_info i{};
    i.size = sizeof i;
    T_CHECK(inspect_file(test_host(), data, size, &i) == want);
    return i;
}

void test_inspect_matches() {
    for (int finalize = 0; finalize < 2; ++finalize) {
        FileSink s;
        small_file(s, finalize != 0, false);
        const ages_replay_info i = info_of(s.file.data, s.file.size);
        T_CHECK(i.size == sizeof i && i.version == AGES_REPLAY_INFO_VERSION);
        T_CHECK(i.format_version == AGES_REPLAY_FORMAT_VERSION && i.codec_version == AGES_REPLAY_CODEC_VERSION);
        T_CHECK(i.file_flags == (finalize ? AGES_REPLAY_FILEF_FINALIZED : AGES_REPLAY_FILEF_LIVE));
        T_CHECK(i.tick_rate == 60 && i.game_protocol == 7 && i.keyframe_interval_s == 5.0);
        T_CHECK(i.keyframe_count == 2 && i.marker_count == 2 && i.string_count == 4);
        T_CHECK(i.segment_count == (finalize ? 1u : 0u)); // the segment table is part of the index
        T_CHECK(i.start_s == 0.0 && i.duration_s == 2.0);
        T_CHECK(i.created_unix_ms == 1700000000000ull && i.file_size == s.file.size);
        T_CHECK(i.guid[0] == 1 && i.guid[15] == 16);
        T_CHECK(memcmp(&i.space, test_host()->space, sizeof i.space) == 0);
    }
    FileSink s;
    small_file(s, true, false);
    // an older caller's smaller struct: only `size` bytes are written
    ages_replay_info i;
    memset(&i, 0xAB, sizeof i);
    i.size = offsetof(ages_replay_info, start_s);
    T_CHECK_OK(inspect_file(test_host(), s.file.data, s.file.size, &i));
    T_CHECK(i.size == offsetof(ages_replay_info, start_s) && i.keyframe_count == 2);
    T_CHECK(((const uint8_t*)&i)[i.size] == 0xAB);
    i.size = 4;
    T_CHECK(inspect_file(test_host(), s.file.data, s.file.size, &i) == AGES_ERR_INVALID_ARG);
    info_of(s.file.data, 100, AGES_ERR_CORRUPT_DATA);
}

// Recovers `size` bytes and checks that the result is a sound finalized file.
Buf recovered(const uint8_t* data, uint64_t size, double max_duration) {
    Buf out;
    const ages_writer w = writer_to(out);
    T_CHECK_OK(recover_file(test_host(), data, size, &w));
    T_CHECK_OK(open_all(out.data, out.size));
    const ages_replay_info i = info_of(out.data, out.size);
    T_CHECK(i.file_flags == AGES_REPLAY_FILEF_FINALIZED);
    T_CHECK(i.duration_s >= 0.0 && i.duration_s <= max_duration);
    return out;
}

void test_recover_truncated() {
    Rng rng(31);
    for (int finalize = 0; finalize < 2; ++finalize)
        for (int raw = 0; raw < 2; ++raw) {
            FileSink s;
            small_file(s, finalize != 0, raw != 0);
            ages_replay_chunk_header head;
            memcpy(&head, s.file.data + 256, sizeof head);
            const uint64_t head_end = 256 + 40 + pad8(head.disk_size);
            for (int n = 0; n < 50; ++n) {
                const uint64_t cut = head_end + rng.next() % (s.file.size - head_end + 1);
                Buf out = recovered(s.file.data, cut, 2.0);
                out.release();
            }
            // the padding of the last whole chunk may be missing
            Buf out = recovered(s.file.data, s.file.size, 2.0);
            const ages_replay_info i = info_of(out.data, out.size);
            T_CHECK(i.duration_s == 2.0 && i.keyframe_count == 2 && i.marker_count == 2);
            T_CHECK(i.segment_count == (finalize ? 1u : 0u));
            out.release();
            Buf empty;
            const ages_writer w = writer_to(empty);
            T_CHECK(recover_file(test_host(), s.file.data, head_end - 12, &w) == AGES_ERR_CORRUPT_DATA);
            T_CHECK(recover_file(test_host(), s.file.data, 100, &w) == AGES_ERR_CORRUPT_DATA);
            T_CHECK(empty.size == 0);
            empty.release();
        }
}

void test_recover_damage() {
    FileSink s;
    small_file(s, false, true);
    ContainerReader rd;
    MemSource src(s.file.data, s.file.size);
    T_CHECK_OK(rd.open(test_host(), &src));
    T_CHECK(rd.markers.count() == 2);
    const uint64_t marker = rd.chunks[rd.markers[0].chunk].offset;
    const uint64_t second_data = rd.chunks[rd.data_chunks[1]].offset;
    rd.release();

    // a torn summary patch (bad CRC) does not lose the recording
    s.file.data[24] ^= 1;
    info_of(s.file.data, s.file.size, AGES_ERR_CORRUPT_DATA);
    Buf out = recovered(s.file.data, s.file.size, 2.0);
    out.release();
    s.file.data[24] ^= 1;

    // a torn marker is dropped; what follows it stays
    s.file.data[marker + 41] ^= 1;
    out = recovered(s.file.data, s.file.size, 2.0);
    ages_replay_info i = info_of(out.data, out.size);
    T_CHECK(i.marker_count == 1 && i.keyframe_count == 2 && i.duration_s == 2.0);
    out.release();
    s.file.data[marker + 41] ^= 1;

    // a torn DATA chunk ends the valid prefix
    s.file.data[second_data + 50] ^= 1;
    out = recovered(s.file.data, s.file.size, 1.0);
    i = info_of(out.data, out.size);
    T_CHECK(i.duration_s == 1.0 && i.keyframe_count == 2);
    out.release();
    save_corpus("torn_data.agrp", s.file);
}

} // namespace

int main() {
    test_inspect_matches();
    test_recover_truncated();
    test_recover_damage();
    T_CHECK(test_host_live_bytes() == 0);
    return t_finish("test_inspect");
}
