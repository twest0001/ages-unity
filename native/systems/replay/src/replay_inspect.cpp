// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_inspect.cpp - inspect() and recover() over a whole file in memory (AGES own code, MIT).
#include "replay_container.hpp"

namespace ages {
namespace replay {
namespace {

struct MemorySource final : ByteSource {
    const uint8_t* data = nullptr;
    uint64_t size = 0;
    ages_result get(uint64_t offset, uint64_t n, uint32_t, const uint8_t** out) override {
        if (offset > size || n > size - offset) return AGES_ERR_NOT_FOUND;
        *out = data + offset;
        return AGES_OK;
    }
    uint64_t known_size() const override { return size; }
};

// Everything recover() learns while walking the file; releases its own memory.
struct Walk {
    Array<ages_replay_index_entry> index;
    Array<KeyframeInfo> keyframes;
    Array<uint32_t> pending_keyframes; // index entries of keyframes still waiting for their DATA chunk
    Array<uint64_t> voided;            // offsets of torn markers to clear in the copy
    Array<ContainerWriter::Segment> segments;
    Buf names, payload;
    HeadInfo head;
    explicit Walk(const ages_host_api* host) {
        index.b.host = keyframes.b.host = pending_keyframes.b.host = voided.b.host = segments.b.host = names.host =
            payload.host = host;
    }
    ~Walk() {
        index.release();
        keyframes.release();
        pending_keyframes.release();
        voided.release();
        segments.release();
        names.release();
        payload.release();
        head_release(head);
    }
};

// Classes defined by a DATA payload's CLASS records: raises *count to the highest index + 1.
void count_class_records(const uint8_t* data, uint64_t size, uint32_t* count) {
    const uint64_t head = sizeof(ages_replay_frame_header);
    for (uint64_t at = 0; size - at >= head;) {
        ages_replay_frame_header f;
        memcpy(&f, data + at, sizeof f);
        const uint64_t span = (uint64_t)f.frame_size + sizeof f.frame_size;
        if (span < head || span > size - at) return;
        Reader r(data + at + head, span - head);
        while (r.remaining()) {
            const uint8_t kind = r.u8();
            const uint64_t len = r.uleb();
            const uint8_t* p = r.bytes(len);
            if (!p) break;
            if (kind != AGES_REPLAY_REC_CLASS) continue;
            Reader record(p, len);
            const uint32_t index = record.uleb32(AGES_REPLAY_MAX_CLASSES - 1);
            if (record.ok && index >= *count) *count = index + 1;
        }
        at += span;
    }
}

// The newest keyframe lists every class defined up to it; later ones are in the DATA chunks
// that follow. A chunk that does not decode is passed over: inspect() reports what it can read.
ages_result count_classes(ContainerReader& rd, const ages_host_api* host, uint32_t* out) {
    Buf payload;
    payload.host = host;
    uint32_t count = 0, from = 0;
    ages_result r = AGES_OK;
    for (uint32_t i = rd.keyframes.count(); i-- > 0;) {
        r = rd.load_chunk(rd.keyframes[i].chunk, payload);
        if (r == AGES_ERR_OUT_OF_MEMORY) break;
        if (r != AGES_OK || payload.size <= sizeof(ages_replay_keyframe_prefix)) continue;
        Reader body(payload.data + sizeof(ages_replay_keyframe_prefix),
                    payload.size - sizeof(ages_replay_keyframe_prefix));
        const uint32_t n = body.uleb32(AGES_REPLAY_MAX_CLASSES);
        if (!body.ok) continue;
        count = n;
        from = rd.keyframes[i].chunk + 1;
        break;
    }
    for (uint32_t i = from; r != AGES_ERR_OUT_OF_MEMORY && i < rd.chunks.count(); ++i) {
        if (rd.chunks[i].type != AGES_REPLAY_CHUNK_DATA) continue;
        r = rd.load_chunk(i, payload);
        if (r == AGES_OK) count_class_records(payload.data, payload.size, &count);
    }
    payload.release();
    *out = count;
    return r == AGES_ERR_OUT_OF_MEMORY ? r : AGES_OK;
}

ages_result put(const ages_writer* out, const void* data, uint64_t size) {
    return size ? out->write(out->user, data, size) : AGES_OK;
}

} // namespace

ages_result inspect_file(const ages_host_api* host, const void* data, uint64_t size, ages_replay_info* out) {
    if (!host || !data || !out || out->size < 2 * sizeof(uint32_t)) return AGES_ERR_INVALID_ARG;
    MemorySource src;
    src.data = static_cast<const uint8_t*>(data);
    src.size = size;
    ContainerReader rd;
    ages_result r = rd.open(host, &src);
    if (r != AGES_OK) return r;

    ages_replay_info info{};
    info.version = AGES_REPLAY_INFO_VERSION;
    info.format_version = rd.summary.format_version;
    info.codec_version = rd.head.fixed.codec_version;
    info.file_flags = rd.summary.flags;
    info.tick_rate = rd.head.fixed.tick_rate;
    info.game_protocol = rd.head.fixed.game_protocol;
    r = count_classes(rd, host, &info.class_count);
    if (r != AGES_OK) {
        rd.release();
        return r;
    }
    info.keyframe_count = rd.keyframes.count();
    info.marker_count = rd.markers.count();
    info.segment_count = rd.segments.count();
    info.string_count = rd.head.strings.count();
    info.start_s = (double)rd.start_us() * 1e-6;
    // A finalized summary has the writer's last frame time; a live one may lag or lead the chunks.
    const uint64_t duration = rd.finalized ? rd.summary.duration_us : rd.end_us() - rd.start_us();
    info.duration_s = (double)duration * 1e-6;
    info.keyframe_interval_s = rd.head.fixed.keyframe_interval_s;
    info.created_unix_ms = rd.head.fixed.created_unix_ms;
    info.file_size = size;
    memcpy(info.guid, rd.summary.guid, sizeof info.guid);
    info.space = rd.head.fixed.space;
    rd.release();

    info.size = out->size < sizeof info ? out->size : (uint32_t)sizeof info;
    memcpy(out, &info, info.size);
    return AGES_OK;
}

// Writes a finalized copy of the valid prefix: the walk stops at the first chunk that is torn,
// fails its CRC or breaks a container rule. A torn marker is only cleared.
ages_result recover_file(const ages_host_api* host, const void* data, uint64_t size, const ages_writer* out) {
    if (!host || !data || !out || !out->write) return AGES_ERR_INVALID_ARG;
    if (size < kSummarySize) return AGES_ERR_CORRUPT_DATA;
    const uint8_t* file = static_cast<const uint8_t*>(data);
    ages_replay_file_summary sum;
    // No CRC check: a crash during the in-place summary patch must not lose the recording.
    ages_result r = summary_parse(file, &sum, false);
    if (r != AGES_OK) return r;

    Walk w(host);
    uint64_t offset = kSummarySize, end = kSummarySize, stream_bytes = 0;
    uint64_t data_end_us = 0, last_us = 0;
    bool has_data = false;
    uint32_t seq = 0;

    while (size - offset >= kChunkHeaderSize && seq < kMaxWrittenChunks) {
        ages_replay_chunk_header h;
        memcpy(&h, file + offset, sizeof h);
        if (!chunk_header_valid(h) || h.seq != seq || size - offset - kChunkHeaderSize < h.disk_size) break;
        const uint8_t* payload = file + offset + kChunkHeaderSize;
        const uint64_t next = offset + kChunkHeaderSize + pad8(h.disk_size);
        if ((seq == 0) != (h.type == AGES_REPLAY_CHUNK_HEAD)) break;

        if (h.type == AGES_REPLAY_CHUNK_INDX) {
            // Keep the segment table of a finalized file; the index itself is rebuilt.
            Array<ages_replay_index_entry> old;
            old.b.host = host;
            if (crc32(payload, h.disk_size) == h.crc32 &&
                index_decode(payload, h.disk_size, offset, h.seq, old, w.segments, w.names) != AGES_OK) {
                w.segments.b.clear();
                w.names.clear();
            }
            old.release();
            break;
        }
        if (h.type != AGES_REPLAY_CHUNK_VOID) {
            r = chunk_payload_decode(host, h, payload, w.payload);
            if (r == AGES_ERR_OUT_OF_MEMORY) return r;
            MarkerView marker;
            if (h.type == AGES_REPLAY_CHUNK_MARK &&
                (r != AGES_OK || marker_parse(w.payload.data, w.payload.size, &marker) != AGES_OK)) {
                if (!w.voided.push(offset)) return AGES_ERR_OUT_OF_MEMORY;
            } else {
                if (r != AGES_OK) break;
                if (h.type == AGES_REPLAY_CHUNK_HEAD) {
                    r = head_parse(host, w.payload.data, w.payload.size, w.head);
                    if (r != AGES_OK) return r;
                } else if (h.type == AGES_REPLAY_CHUNK_KEYF) {
                    KeyframeInfo k;
                    if (w.payload.size < sizeof k.prefix) break;
                    memcpy(&k.prefix, w.payload.data, sizeof k.prefix);
                    k.chunk = w.index.count();
                    if (!keyframe_valid(k.prefix, h.seq, h.time_start_us, w.keyframes, UINT32_MAX)) break;
                    if (!w.keyframes.push(k) || !w.pending_keyframes.push(w.keyframes.count() - 1))
                        return AGES_ERR_OUT_OF_MEMORY;
                    if (h.time_start_us > last_us) last_us = h.time_start_us;
                } else if (h.type == AGES_REPLAY_CHUNK_DATA) {
                    if (has_data && h.time_start_us < data_end_us) break;
                    bool skips = false;
                    for (uint32_t i = 0; i < w.pending_keyframes.count(); ++i)
                        skips |= w.keyframes[w.pending_keyframes[i]].prefix.data_chunk_seq > h.seq;
                    if (skips) break;
                    w.pending_keyframes.b.clear();
                    has_data = true;
                    data_end_us = h.time_end_us;
                    if (h.time_end_us > last_us) last_us = h.time_end_us;
                    stream_bytes += h.mem_size;
                }
                const ages_replay_index_entry e{h.type, h.seq, offset, h.time_start_us, h.time_end_us};
                if (!w.index.push(e)) return AGES_ERR_OUT_OF_MEMORY;
            }
        }
        seq += 1;
        end = next;
        if (next > size) break; // the last chunk's padding is missing
        offset = next;
    }
    if (!w.index.count()) return AGES_ERR_CORRUPT_DATA; // not even a HEAD

    const uint64_t start_us = w.keyframes.count() ? w.keyframes[0].prefix.time_us : 0;

    Buf indx, tail;
    indx.host = tail.host = host;
    r = index_encode(w.index.data(), w.index.count(), w.segments.data(), w.segments.count(), w.names.data, indx);
    if (r == AGES_OK)
        r = chunk_encode(host, AGES_REPLAY_CHUNK_INDX, indx.data, indx.size, 0, 0, seq, 0, true, tail);
    if (r == AGES_OK) {
        sum.flags &= ~AGES_REPLAY_FILEF_LIVE;
        sum.flags |= AGES_REPLAY_FILEF_FINALIZED;
        sum.index_offset = end;
        sum.chunk_count = seq + 1;
        sum.duration_us = last_us > start_us ? last_us - start_us : 0;
        sum.stream_bytes = stream_bytes;
        summary_seal(sum);
        r = put(out, &sum, sizeof sum);
    }
    // Copy the prefix, clearing the type of torn markers.
    uint64_t pos = kSummarySize;
    const uint32_t void_type = AGES_REPLAY_CHUNK_VOID;
    for (uint32_t i = 0; r == AGES_OK && i < w.voided.count(); ++i) {
        r = put(out, file + pos, w.voided[i] - pos);
        if (r == AGES_OK) r = put(out, &void_type, sizeof void_type);
        pos = w.voided[i] + sizeof void_type;
    }
    if (r == AGES_OK) r = put(out, file + pos, (end < size ? end : size) - pos);
    const uint8_t zeros[8] = {};
    if (r == AGES_OK && end > size) r = put(out, zeros, end - size);
    if (r == AGES_OK) r = put(out, tail.data, tail.size);
    indx.release();
    tail.release();
    return r;
}

} // namespace replay
} // namespace ages
