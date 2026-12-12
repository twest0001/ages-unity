// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/ReplayHelper.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
//
// Changes: the frame is a fixed header (size, segment, microsecond time, tick, record
// count) plus length-prefixed typed records, in place of level index, float seconds,
// export data, level names, external data and raw packets with a zero terminator. A frame
// is skipped by its size instead of by stored seek offsets, and every size, count and time
// from the file is checked against the remaining bytes and the chunk's range.
#include "replay_frame.hpp"

namespace ages {
namespace replay {

static const uint32_t kHeaderAfterSize = (uint32_t)sizeof(ages_replay_frame_header) - 4u;

bool begin_frame_envelope(Buf& out, FrameEnvelope* env, uint32_t segment_index, uint64_t time_us, uint32_t tick) {
    ages_replay_frame_header h = {};
    h.segment_index = segment_index;
    h.time_us = time_us;
    h.tick = tick;
    env->at = out.size;
    return out.append(&h, sizeof h);
}

bool end_frame_envelope(Buf& out, const FrameEnvelope& env, uint32_t record_count) {
    const uint64_t size = out.size - env.at - 4u;
    if (size > AGES_REPLAY_MAX_CHUNK_BYTES || record_count > AGES_REPLAY_MAX_RECORDS) return false;
    const uint32_t size32 = (uint32_t)size;
    memcpy(out.data + env.at, &size32, 4);
    memcpy(out.data + env.at + offsetof(ages_replay_frame_header, record_count), &record_count, 4);
    return true;
}

FrameIterator::FrameIterator(const void* data, uint64_t size, uint64_t chunk_t0_us, uint64_t chunk_t1_us)
    : r(data, size), t0(chunk_t0_us), t1(chunk_t1_us), last_time(chunk_t0_us) {}

ages_result FrameIterator::next(FrameHeaderView* out) {
    if (!r.ok) return AGES_ERR_CORRUPT_DATA;
    if (!r.remaining()) return AGES_ERR_NOT_FOUND;
    const uint8_t* p = r.bytes(sizeof(ages_replay_frame_header));
    if (!p) return AGES_ERR_CORRUPT_DATA;
    ages_replay_frame_header h;
    memcpy(&h, p, sizeof h);
    if (h.frame_size < kHeaderAfterSize || h.record_count > AGES_REPLAY_MAX_RECORDS ||
        h.segment_index > AGES_REPLAY_MAX_SEGMENTS || h.segment_index < last_segment ||
        h.time_us < last_time || h.time_us > t1) {
        r.ok = false;
        return AGES_ERR_CORRUPT_DATA;
    }
    const uint64_t records_size = h.frame_size - kHeaderAfterSize;
    const uint8_t* records = r.bytes(records_size);
    // A record is at least a kind and a length.
    if (!records || (uint64_t)h.record_count * 2 > records_size) {
        r.ok = false;
        return AGES_ERR_CORRUPT_DATA;
    }
    last_time = h.time_us;
    last_segment = h.segment_index;
    out->h = h;
    out->records = records;
    out->records_size = records_size;
    return AGES_OK;
}

RecordIterator::RecordIterator(const FrameHeaderView& f) : r(f.records, f.records_size), left(f.h.record_count) {}

ages_result RecordIterator::next(RecordView* out) {
    if (!r.ok) return AGES_ERR_CORRUPT_DATA;
    if (!left) {
        // The records must land exactly on the frame end.
        return r.remaining() ? AGES_ERR_CORRUPT_DATA : AGES_ERR_NOT_FOUND;
    }
    const uint8_t kind = r.u8();
    const uint32_t size = r.uleb32(AGES_REPLAY_MAX_CHUNK_BYTES);
    const uint8_t* payload = r.bytes(size);
    if (!r.ok) return AGES_ERR_CORRUPT_DATA;
    --left;
    out->kind = kind;
    out->payload = payload;
    out->size = size;
    return AGES_OK;
}

} // namespace replay
} // namespace ages
