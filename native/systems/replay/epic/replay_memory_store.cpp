// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/NetworkReplayStreaming/InMemoryNetworkReplayStreaming/{Public/InMemoryNetworkReplayStreaming.h,Private/InMemoryNetworkReplayStreaming.cpp}
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
//
// replay_memory_store.cpp - see replay_memory_store.hpp.
//
// Ported logic: the in-memory streamer's retention (trim by a time window, always keeping the
// newest checkpoint at or before the window start and everything after it) and its goto in a
// ring. Unlike the original archive, a read never spans chunks without a bounds check: all
// access goes through at(), which refuses ranges that are not fully retained.
#include "replay_memory_store.hpp"

namespace ages {
namespace replay {

static ChunkInfo info_of(const ages_replay_chunk_header& h, uint64_t offset) {
    return ChunkInfo{h.type, h.flags, h.disk_size, h.mem_size, offset,
                     h.time_start_us, h.time_end_us, h.seq, h.crc32};
}

void MemoryStore::init(const ages_host_api* h) {
    host = h;
    file.host = chunks.b.host = segments.b.host = segment_names.host = h;
}

void MemoryStore::release() {
    file.release();
    chunks.release();
    segments.release();
    segment_names.release();
    base_offset = head_end = 0;
}

uint64_t MemoryStore::end_offset() const {
    return head_end ? base_offset + (file.size - head_end) : file.size;
}

const uint8_t* MemoryStore::at(uint64_t offset, uint64_t size) const {
    const uint64_t fixed = head_end ? head_end : file.size;
    if (offset <= fixed && size <= fixed - offset) return file.data ? file.data + offset : nullptr;
    // Untrimmed, the head and the chunks are one contiguous range.
    if (head_end && base_offset == head_end && offset <= file.size && size <= file.size - offset)
        return file.data + offset;
    if (head_end && offset >= base_offset) {
        const uint64_t pos = head_end + (offset - base_offset);
        if (pos <= file.size && size <= file.size - pos) return file.data + pos;
    }
    return nullptr;
}

ages_result MemoryStore::Source::get(uint64_t offset, uint64_t size, uint32_t, const uint8_t** out) {
    const uint8_t* p = owner->at(offset, size);
    if (!p) return AGES_ERR_NOT_FOUND;
    *out = p;
    return AGES_OK;
}

uint64_t MemoryStore::Source::known_size() const { return owner->end_offset(); }

ByteSource* MemoryStore::as_source() {
    source.owner = this;
    return &source;
}

uint64_t MemoryStore::memory_bytes() const {
    return file.cap + chunks.b.cap + segments.b.cap + segment_names.cap;
}

ages_result MemoryStore::add_segment(uint64_t time_us, const char* name) {
    if (!name) return AGES_ERR_INVALID_ARG;
    const size_t len = strlen(name);
    if (len > AGES_REPLAY_MAX_STRING_BYTES || segments.count() >= AGES_REPLAY_MAX_SEGMENTS)
        return AGES_ERR_INVALID_ARG;
    const ContainerWriter::Segment s{time_us, (uint32_t)segment_names.size, (uint32_t)len};
    if (!segment_names.append(name, len) || !segments.push(s)) return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

// Drops the segments that ended before the window: the newest one at or before `from_us`
// stays, as it is the one in effect when the window starts.
static void trim_segments(MemoryStore& s, uint64_t from_us) {
    uint32_t first = 0;
    for (uint32_t i = 1; i < s.segments.count(); ++i)
        if (s.segments[i].time_us <= from_us) first = i;
    if (!first) return;
    const uint32_t cut = s.segments[first].name_off;
    memmove(s.segment_names.data, s.segment_names.data + cut, s.segment_names.size - cut);
    s.segment_names.size -= cut;
    memmove(s.segments.data(), s.segments.data() + first,
            (size_t)(s.segments.count() - first) * sizeof(ContainerWriter::Segment));
    s.segments.b.size -= (uint64_t)first * sizeof(ContainerWriter::Segment);
    for (uint32_t i = 0; i < s.segments.count(); ++i) s.segments[i].name_off -= cut;
}

// Hot-swap state: the retained bytes and where they sit; the chunk table is rebuilt from the
// chunk headers on load, so it cannot disagree with them.
ages_result MemoryStore::save_state(Buf& out) const {
    const uint32_t segs = segments.count(), name_bytes = (uint32_t)segment_names.size;
    bool ok = out.append(&head_end, 8) && out.append(&base_offset, 8) && out.append(&file.size, 8) &&
              out.append(file.data, file.size) && out.append(&segs, 4) && out.append(&name_bytes, 4) &&
              out.append(segment_names.data, name_bytes);
    for (uint32_t i = 0; i < segs && ok; ++i) ok = out.append(&segments[i], sizeof segments[i]);
    return ok ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result MemoryStore::load_state(Reader& r) {
    if (file.size) return AGES_ERR_STATE;
    const uint64_t head = r.u64(), base = r.u64(), size = r.u64();
    const uint8_t* bytes = r.bytes(size);
    if (!r.ok) return AGES_ERR_CORRUPT_DATA;
    // Empty, summary only, or summary + HEAD + chunks.
    if (head == 0 ? (base != 0 || (size != 0 && size != kSummarySize))
                  : (head < kSummarySize + kChunkHeaderSize || head > size || base < head || base > (1ull << 62) ||
                     (base & 7)))
        return AGES_ERR_CORRUPT_DATA;
    if (!file.append(bytes, size)) return AGES_ERR_OUT_OF_MEMORY;
    head_end = head;
    base_offset = base;
    for (uint64_t offset = kSummarySize; head && offset < end_offset();) {
        const bool is_head = chunks.count() == 0;
        const uint8_t* p = at(offset, kChunkHeaderSize);
        ages_replay_chunk_header h;
        if (p) memcpy(&h, p, sizeof h);
        if (!p || !chunk_header_valid(h) || (h.type == AGES_REPLAY_CHUNK_HEAD) != is_head ||
            !at(offset, kChunkHeaderSize + pad8(h.disk_size)) ||
            (is_head && kSummarySize + kChunkHeaderSize + pad8(h.disk_size) != head))
            return AGES_ERR_CORRUPT_DATA;
        if (!chunks.push(info_of(h, offset))) return AGES_ERR_OUT_OF_MEMORY;
        offset = is_head ? base : offset + kChunkHeaderSize + pad8(h.disk_size);
    }
    const uint32_t segs = r.u32(), name_bytes = r.u32();
    const uint8_t* names = r.bytes(name_bytes);
    if (!r.ok || segs > AGES_REPLAY_MAX_SEGMENTS) return AGES_ERR_CORRUPT_DATA;
    if (!segment_names.append(names, name_bytes)) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t next_name = 0; // names are stored back to back, in segment order
    for (uint32_t i = 0; i < segs; ++i) {
        ContainerWriter::Segment s{};
        s.time_us = r.u64();
        s.name_off = r.u32();
        s.name_len = r.u32();
        if (!r.ok || s.name_off != next_name || s.name_len > AGES_REPLAY_MAX_STRING_BYTES ||
            s.name_len > name_bytes - next_name)
            return AGES_ERR_CORRUPT_DATA;
        next_name += s.name_len;
        if (!segments.push(s)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result MemoryStore::append(uint64_t offset, const void* data, uint64_t size) {
    if (!data || !size) return AGES_ERR_INVALID_ARG;
    if (offset == 0) { // the summary starts a new recording
        if (size != kSummarySize) return AGES_ERR_INVALID_ARG;
        file.clear();
        chunks.b.clear();
        segments.b.clear();
        segment_names.clear();
        base_offset = head_end = 0;
        return file.append(data, size) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    }
    // Otherwise exactly one chunk (header + payload + padding), in file order.
    if (offset != end_offset() || size < kChunkHeaderSize || file.size < kSummarySize) return AGES_ERR_INVALID_ARG;
    ages_replay_chunk_header h;
    memcpy(&h, data, sizeof h);
    if (!chunk_header_valid(h) || kChunkHeaderSize + pad8(h.disk_size) != size) return AGES_ERR_INVALID_ARG;
    if (!chunks.b.reserve(chunks.b.size + sizeof(ChunkInfo)) || !file.append(data, size))
        return AGES_ERR_OUT_OF_MEMORY;
    chunks.push(info_of(h, offset));
    if (!head_end) { // that was HEAD
        head_end = file.size;
        base_offset = head_end;
    }
    return AGES_OK;
}

ages_result MemoryStore::patch(uint64_t offset, const void* data, uint64_t size) {
    if (!data || !size || size > end_offset() || offset > end_offset() - size) return AGES_ERR_INVALID_ARG;
    const uint8_t* p = at(offset, size);
    if (!p) return AGES_ERR_NOT_FOUND; // trimmed away: the writer appends instead
    memcpy(file.data + (p - file.data), data, size);
    // Keep the chunk table in step (a VOIDed or replaced marker).
    for (uint32_t i = 0; i < chunks.count(); ++i)
        if (chunks[i].offset == offset) {
            const uint8_t* hp = at(offset, kChunkHeaderSize);
            ages_replay_chunk_header h;
            if (hp) { memcpy(&h, hp, sizeof h); chunks[i] = info_of(h, offset); }
            break;
        }
    return AGES_OK;
}

// The keyframe prefix of a retained KEYF chunk.
static bool prefix_of(const MemoryStore& s, const ChunkInfo& c, ages_replay_keyframe_prefix* out) {
    const uint8_t* p = c.type == AGES_REPLAY_CHUNK_KEYF && c.disk_size >= sizeof *out
                           ? s.at(c.offset + kChunkHeaderSize, sizeof *out)
                           : nullptr;
    if (!p) return false;
    memcpy(out, p, sizeof *out);
    return true;
}

// Index in `chunks` of the newest FULL keyframe with time <= t_us, or -1.
static int64_t full_keyframe_at_or_before(const MemoryStore& s, uint64_t t_us) {
    for (uint32_t i = s.chunks.count(); i-- > 0;) {
        ages_replay_keyframe_prefix p;
        if (s.chunks[i].time_start_us <= t_us && prefix_of(s, s.chunks[i], &p) && p.kind == AGES_REPLAY_KEYF_FULL)
            return i;
    }
    return -1;
}

ages_result MemoryStore::trim(uint64_t keep_from_us) {
    const int64_t k = full_keyframe_at_or_before(*this, keep_from_us);
    if (k < 0) return AGES_OK;
    trim_segments(*this, chunks[(uint32_t)k].time_start_us);
    if (k <= 1) return AGES_OK; // nothing before it but HEAD
    const uint32_t first = (uint32_t)k;
    const uint64_t new_base = chunks[first].offset;
    const uint64_t pos = head_end + (new_base - base_offset);
    memmove(file.data + head_end, file.data + pos, file.size - pos);
    file.size -= pos - head_end;
    base_offset = new_base;
    // chunks[0] is HEAD and stays.
    memmove(chunks.data() + 1, chunks.data() + first, (size_t)(chunks.count() - first) * sizeof(ChunkInfo));
    chunks.b.size -= (uint64_t)(first - 1) * sizeof(ChunkInfo);
    return AGES_OK;
}

// A standalone finalized file: summary, HEAD, the FULL keyframe at or before `from_us`, the
// DATA and KEYF chunks that follow it through `to_us` (the later keyframes are the clip's seek
// points), the markers that overlap that range, and an INDX. Chunks are renumbered and the
// first keyframe becomes keyframe 0.
ages_result MemoryStore::snapshot(uint64_t from_us, uint64_t to_us, const ages_writer* out) {
    if (!out || !out->write || to_us < from_us) return AGES_ERR_INVALID_ARG;
    if (!head_end) return AGES_ERR_STATE;
    int64_t k = full_keyframe_at_or_before(*this, from_us);
    if (k < 0) { // older than the window: start at the oldest keyframe
        for (uint32_t i = 0; i < chunks.count() && k < 0; ++i) {
            ages_replay_keyframe_prefix p;
            if (prefix_of(*this, chunks[i], &p) && p.kind == AGES_REPLAY_KEYF_FULL) k = i;
        }
    }
    if (k < 0) return AGES_ERR_STATE;
    const uint64_t start_us = chunks[(uint32_t)k].time_start_us;
    ages_replay_keyframe_prefix first;
    if (!prefix_of(*this, chunks[(uint32_t)k], &first)) return AGES_ERR_INTERNAL;

    Array<uint32_t> pick;
    Array<ages_replay_index_entry> index;
    Buf indx, chunk, tail;
    pick.b.host = index.b.host = indx.host = chunk.host = tail.host = host;
    ages_result r = AGES_OK;
    uint64_t offset = kSummarySize, stream_bytes = 0, end_us = start_us;

    for (uint32_t i = 0; i < chunks.count() && r == AGES_OK; ++i) {
        const ChunkInfo& c = chunks[i];
        bool keep = i == 0 || i == (uint32_t)k;
        if (i > (uint32_t)k && (c.type == AGES_REPLAY_CHUNK_DATA || c.type == AGES_REPLAY_CHUNK_KEYF))
            keep = c.time_start_us <= to_us;
        else if (c.type == AGES_REPLAY_CHUNK_MARK) // a marker may precede the keyframe in the file
            keep = c.time_end_us >= start_us && c.time_start_us <= to_us;
        if (!keep) continue;
        const uint32_t seq = pick.count();
        if (c.type == AGES_REPLAY_CHUNK_DATA) {
            stream_bytes += c.mem_size;
            if (c.time_end_us > end_us) end_us = c.time_end_us;
        }
        const ages_replay_index_entry e{c.type, seq, offset, c.time_start_us, c.time_end_us};
        if (!pick.push(i) || !index.push(e)) r = AGES_ERR_OUT_OF_MEMORY;
        offset += kChunkHeaderSize + pad8(c.disk_size);
    }

    uint32_t seg_first = 0, seg_end = 0;
    for (uint32_t i = 0; i < segments.count(); ++i) {
        if (segments[i].time_us <= start_us) seg_first = i;
        if (segments[i].time_us <= to_us) seg_end = i + 1;
    }

    ages_replay_file_summary sum{};
    if (r == AGES_OK) {
        r = index_encode(index.data(), index.count(), segments.data() + seg_first, seg_end - seg_first,
                         segment_names.data, indx);
        if (r == AGES_OK)
            r = chunk_encode(host, AGES_REPLAY_CHUNK_INDX, indx.data, indx.size, 0, 0, pick.count(), 0, true, tail);
    }
    if (r == AGES_OK) {
        memcpy(&sum, file.data, sizeof sum);
        sum.flags = (sum.flags & ~AGES_REPLAY_FILEF_LIVE) | AGES_REPLAY_FILEF_FINALIZED;
        sum.duration_us = end_us - start_us;
        sum.stream_bytes = stream_bytes;
        sum.index_offset = offset;
        sum.chunk_count = pick.count() + 1;
        summary_seal(sum);
        r = out->write(out->user, &sum, sizeof sum);
    }
    uint64_t stream_before = 0; // DATA bytes ahead of the chunk being written
    for (uint32_t seq = 0; seq < pick.count() && r == AGES_OK; ++seq) {
        const ChunkInfo& c = chunks[pick[seq]];
        const uint64_t bytes = kChunkHeaderSize + pad8(c.disk_size);
        const uint8_t* p = at(c.offset, bytes);
        chunk.clear();
        if (!p) { r = AGES_ERR_INTERNAL; break; }
        if (!chunk.append(p, bytes)) { r = AGES_ERR_OUT_OF_MEMORY; break; }
        ages_replay_chunk_header h;
        memcpy(&h, chunk.data, sizeof h);
        h.seq = seq;
        if (c.type == AGES_REPLAY_CHUNK_KEYF) {
            ages_replay_keyframe_prefix kp;
            memcpy(&kp, chunk.data + kChunkHeaderSize, sizeof kp);
            // Every later keyframe is kept, so delta chains stay whole.
            kp.keyframe_index -= first.keyframe_index;
            kp.base_full_index -= first.keyframe_index;
            kp.data_chunk_seq = seq + 1; // the first DATA chunk at or after this, as the recorder writes it
            kp.stream_offset = stream_before;
            memcpy(chunk.data + kChunkHeaderSize, &kp, sizeof kp);
            h.crc32 = crc32(chunk.data + kChunkHeaderSize, h.disk_size);
        }
        memcpy(chunk.data, &h, sizeof h);
        if (c.type == AGES_REPLAY_CHUNK_DATA) stream_before += c.mem_size;
        r = out->write(out->user, chunk.data, chunk.size);
    }
    if (r == AGES_OK) r = out->write(out->user, tail.data, tail.size);

    pick.release();
    index.release();
    indx.release();
    chunk.release();
    tail.release();
    return r;
}

} // namespace replay
} // namespace ages
