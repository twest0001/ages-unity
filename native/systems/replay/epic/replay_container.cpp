// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/NetworkReplayStreaming/LocalFileNetworkReplayStreaming/{Public/LocalFileNetworkReplayStreaming.h,Private/LocalFileNetworkReplayStreaming.cpp}
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
//
// replay_container.cpp - see replay_container.hpp.
//
// Ported logic: ReadReplayInfo (validation order, overlap and duplicate checks), WriteReplayInfo
// (summary rewritten in place), FlushStream / FlushCheckpointInternal (typed chunk appends),
// AddOrUpdateEvent (replace in place, or clear and append), GotoTimeInMS (keyframe selection).
// Retargeted at the AGRP layout: FArchive -> Buf/Reader, file tasks -> ByteSink ops and
// ByteSource requests, and every size, offset, count and index is bounds-checked.
#include "replay_container.hpp"
#include "replay_memory_store.hpp"

namespace ages {
namespace replay {

// ---- chunk helpers ----------------------------------------------------------

bool chunk_header_valid(const ages_replay_chunk_header& h) {
    if (h.type == 0 || (h.flags & ~AGES_REPLAY_CHUNKF_ZSTD)) return false;
    if (h.disk_size > AGES_REPLAY_MAX_CHUNK_BYTES || h.mem_size > AGES_REPLAY_MAX_CHUNK_BYTES) return false;
    if (h.time_end_us < h.time_start_us) return false;
    if (h.flags & AGES_REPLAY_CHUNKF_ZSTD) {
        if (h.type == AGES_REPLAY_CHUNK_HEAD || h.type == AGES_REPLAY_CHUNK_INDX) return false;
        if (h.disk_size == 0 || h.mem_size > (uint64_t)h.disk_size * AGES_REPLAY_MAX_ZSTD_RATIO) return false;
    } else if (h.mem_size != h.disk_size) {
        return false;
    }
    return true;
}

ages_result chunk_encode(const ages_host_api* host, uint32_t type, const void* payload, uint64_t size,
                         uint64_t t0_us, uint64_t t1_us, uint32_t seq, int32_t level, bool no_compress, Buf& out) {
    if (size > AGES_REPLAY_MAX_CHUNK_BYTES || (size && !payload) || t1_us < t0_us) return AGES_ERR_INVALID_ARG;
    const uint64_t prefix = type == AGES_REPLAY_CHUNK_KEYF ? sizeof(ages_replay_keyframe_prefix) : 0;
    if (size < prefix) return AGES_ERR_INVALID_ARG;
    const uint8_t* src = static_cast<const uint8_t*>(payload);
    const bool compress = !no_compress &&
                          (type == AGES_REPLAY_CHUNK_DATA || type == AGES_REPLAY_CHUNK_KEYF ||
                           (type == AGES_REPLAY_CHUNK_MARK && size > 256));
    const uint64_t start = out.size;
    if (!out.resize(start + kChunkHeaderSize) || !out.append(src, prefix)) return AGES_ERR_OUT_OF_MEMORY;
    bool packed = false;
    if (compress) {
        const ages_result r = zcompress(host, level, src + prefix, size - prefix, out);
        if (r != AGES_OK) { out.size = start; return r; }
        const uint64_t frame = out.size - start - kChunkHeaderSize - prefix;
        // Store raw when compression does not help, or would exceed the reader's bomb ratio.
        packed = prefix + frame < size && size - prefix <= frame * AGES_REPLAY_MAX_ZSTD_RATIO;
        if (!packed) out.size = start + kChunkHeaderSize + prefix;
    }
    if (!packed && !out.append(src + prefix, size - prefix)) { out.size = start; return AGES_ERR_OUT_OF_MEMORY; }

    ages_replay_chunk_header h{};
    h.type = type;
    h.flags = packed ? AGES_REPLAY_CHUNKF_ZSTD : 0;
    h.disk_size = (uint32_t)(out.size - start - kChunkHeaderSize);
    h.mem_size = (uint32_t)size;
    h.time_start_us = t0_us;
    h.time_end_us = t1_us;
    h.seq = seq;
    h.crc32 = crc32(out.data + start + kChunkHeaderSize, h.disk_size);
    memcpy(out.data + start, &h, sizeof h);
    if (!out.resize(start + kChunkHeaderSize + pad8(h.disk_size))) { out.size = start; return AGES_ERR_OUT_OF_MEMORY; }
    return AGES_OK;
}

ages_result chunk_payload_decode(const ages_host_api* host, const ages_replay_chunk_header& h,
                                 const uint8_t* payload, Buf& out) {
    if (!chunk_header_valid(h) || crc32(payload, h.disk_size) != h.crc32) return AGES_ERR_CORRUPT_DATA;
    out.clear();
    if (!(h.flags & AGES_REPLAY_CHUNKF_ZSTD))
        return out.append(payload, h.disk_size) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    const uint64_t prefix = h.type == AGES_REPLAY_CHUNK_KEYF ? sizeof(ages_replay_keyframe_prefix) : 0;
    if (h.disk_size < prefix || h.mem_size < prefix) return AGES_ERR_CORRUPT_DATA;
    const ages_result r = zdecompress(host, payload + prefix, h.disk_size - prefix, h.mem_size - prefix, out);
    if (r != AGES_OK) return r;
    if (prefix) {
        if (!out.resize(h.mem_size)) return AGES_ERR_OUT_OF_MEMORY;
        memmove(out.data + prefix, out.data, h.mem_size - prefix);
        memcpy(out.data, payload, prefix);
    }
    return AGES_OK;
}

ages_result marker_parse(const void* payload, uint64_t size, MarkerView* out) {
    Reader r(payload, size);
    const uint8_t* p = r.bytes(sizeof out->prefix);
    if (!p) return AGES_ERR_CORRUPT_DATA;
    memcpy(&out->prefix, p, sizeof out->prefix);
    const ages_replay_marker_prefix& m = out->prefix;
    if (m.name_len > AGES_REPLAY_MAX_STRING_BYTES || m.group_len > AGES_REPLAY_MAX_STRING_BYTES ||
        m.meta_len > AGES_REPLAY_MAX_STRING_BYTES || m.data_size > AGES_REPLAY_MAX_MARKER_BYTES ||
        m.time_end_us < m.time_start_us)
        return AGES_ERR_CORRUPT_DATA;
    out->name = reinterpret_cast<const char*>(r.bytes(m.name_len));
    out->group = reinterpret_cast<const char*>(r.bytes(m.group_len));
    out->meta = reinterpret_cast<const char*>(r.bytes(m.meta_len));
    out->data = r.bytes(m.data_size);
    return r.ok ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

uint32_t name_id_of(const char* s, uint32_t len) {
    if (!len) return 0;
    uint32_t h = 2166136261u; // FNV-1a, as ages_name_id
    for (uint32_t i = 0; i < len; ++i) { h ^= (uint8_t)s[i]; h *= 16777619u; }
    return h;
}

bool keyframe_valid(const ages_replay_keyframe_prefix& p, uint32_t seq, uint64_t t0_us,
                    const Array<KeyframeInfo>& previous, uint32_t first_data_seq) {
    if (p.time_us != t0_us) return false;
    if (p.data_chunk_seq <= seq || p.data_chunk_seq > first_data_seq) return false;
    const uint32_t n = previous.count();
    if (n && (p.keyframe_index <= previous[n - 1].prefix.keyframe_index || p.time_us < previous[n - 1].prefix.time_us))
        return false; // indices unique and increasing, times sorted
    if (p.kind == AGES_REPLAY_KEYF_FULL) return p.base_full_index == p.keyframe_index;
    if (p.kind != AGES_REPLAY_KEYF_DELTA || p.base_full_index >= p.keyframe_index || !n) return false;
    // A delta continues the chain of the keyframe right before it, back to a FULL one.
    const ages_replay_keyframe_prefix& q = previous[n - 1].prefix;
    return q.base_full_index == p.base_full_index && q.keyframe_index == p.keyframe_index - 1 &&
           p.keyframe_index - p.base_full_index < 64;
}

ages_result index_encode(const ages_replay_index_entry* entries, uint32_t entry_count,
                         const ContainerWriter::Segment* segments, uint32_t segment_count,
                         const uint8_t* names, Buf& out) {
    uint32_t counts[2] = {0, segment_count};
    for (uint32_t i = 0; i < entry_count; ++i) counts[0] += entries[i].type != AGES_REPLAY_CHUNK_VOID;
    out.clear();
    if (!out.append(counts, sizeof counts)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < entry_count; ++i)
        if (entries[i].type != AGES_REPLAY_CHUNK_VOID && !out.append(&entries[i], sizeof entries[i]))
            return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < segment_count; ++i)
        if (!out.append(&segments[i].time_us, sizeof(uint64_t)) ||
            !put_str(out, reinterpret_cast<const char*>(names + segments[i].name_off), segments[i].name_len))
            return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

ages_result index_decode(const void* payload, uint64_t size, uint64_t index_offset, uint32_t index_seq,
                         Array<ages_replay_index_entry>& entries, Array<ContainerWriter::Segment>& segments,
                         Buf& names) {
    Reader r(payload, size);
    const uint32_t entry_count = r.u32();
    const uint32_t segment_count = r.u32();
    if (!r.ok || segment_count > AGES_REPLAY_MAX_SEGMENTS || entry_count == 0 || entry_count > index_seq ||
        (uint64_t)entry_count * sizeof(ages_replay_index_entry) > r.remaining())
        return AGES_ERR_CORRUPT_DATA;
    if (!entries.resize(entry_count)) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(entries.data(), r.bytes((uint64_t)entry_count * sizeof(ages_replay_index_entry)),
           (size_t)entry_count * sizeof(ages_replay_index_entry));
    uint64_t min_offset = kSummarySize;
    uint32_t min_seq = 0;
    for (uint32_t i = 0; i < entry_count; ++i) {
        const ages_replay_index_entry& e = entries[i];
        const bool first = i == 0;
        if (e.type == 0 || e.type == AGES_REPLAY_CHUNK_VOID || e.type == AGES_REPLAY_CHUNK_INDX ||
            (e.type == AGES_REPLAY_CHUNK_HEAD) != first || (first && (e.offset != kSummarySize || e.seq != 0)))
            return AGES_ERR_CORRUPT_DATA;
        if (e.offset < min_offset || (e.offset & 7) || e.seq < min_seq || e.seq >= index_seq ||
            e.offset >= index_offset || index_offset - e.offset < kChunkHeaderSize || e.time_end_us < e.time_start_us)
            return AGES_ERR_CORRUPT_DATA;
        min_offset = e.offset + kChunkHeaderSize;
        min_seq = e.seq + 1;
    }
    names.clear();
    segments.b.clear();
    for (uint32_t i = 0; i < segment_count; ++i) {
        ContainerWriter::Segment s;
        s.time_us = r.u64();
        const char* name;
        if (!r.str(&name, &s.name_len, AGES_REPLAY_MAX_STRING_BYTES)) return AGES_ERR_CORRUPT_DATA;
        s.name_off = (uint32_t)names.size;
        if (!names.append(name, s.name_len) || !segments.push(s)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return r.remaining() == 0 ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

// ---- OpQueue ----------------------------------------------------------------

void OpQueue::init(const ages_host_api* host) { ops.host = bytes.host = handed.host = host; }

static ages_result queue_op(OpQueue& q, uint32_t kind, uint64_t offset, const void* data, uint64_t size) {
    if (size == 0) return AGES_OK;
    if (!data) return AGES_ERR_INVALID_ARG;
    ages_replay_write_op op{};
    op.offset = offset;
    op.data = reinterpret_cast<const void*>((uintptr_t)q.bytes.size); // an offset until drained
    op.size = size;
    op.kind = kind;
    const uint64_t before = q.bytes.size;
    if (!q.bytes.append(data, size)) return AGES_ERR_OUT_OF_MEMORY;
    if (!q.ops.append(&op, sizeof op)) { q.bytes.size = before; return AGES_ERR_OUT_OF_MEMORY; }
    return AGES_OK;
}

ages_result OpQueue::append(uint64_t offset, const void* data, uint64_t size) {
    return queue_op(*this, AGES_REPLAY_OP_APPEND, offset, data, size);
}
ages_result OpQueue::patch(uint64_t offset, const void* data, uint64_t size) {
    return queue_op(*this, AGES_REPLAY_OP_PATCH, offset, data, size);
}

ages_result OpQueue::drain(ages_replay_write_op* out, uint32_t capacity, uint32_t* out_count) {
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const uint32_t n = (uint32_t)(ops.size / sizeof(ages_replay_write_op));
    *out_count = n;
    if (n > capacity) return AGES_ERR_BUFFER_TOO_SMALL;
    // The new batch moves to `handed`; the previous batch's bytes are freed.
    handed.release();
    handed = bytes;
    bytes = Buf();
    bytes.host = handed.host;
    for (uint32_t i = 0; i < n; ++i) {
        memcpy(&out[i], ops.data + i * sizeof(ages_replay_write_op), sizeof out[i]);
        out[i].data = handed.data + (uintptr_t)out[i].data;
    }
    ops.clear();
    return AGES_OK;
}

uint64_t OpQueue::pending_bytes() const { return bytes.size; }

void OpQueue::release() {
    ops.release();
    bytes.release();
    handed.release();
}

ages_result OpQueue::save_state(Buf& out) const {
    const uint32_t n = (uint32_t)(ops.size / sizeof(ages_replay_write_op));
    bool ok = out.append(&n, sizeof n);
    for (uint32_t i = 0; i < n && ok; ++i) {
        ages_replay_write_op op;
        memcpy(&op, ops.data + i * sizeof op, sizeof op);
        ok = out.append(&op.kind, sizeof op.kind) && out.append(&op.offset, sizeof op.offset) &&
             out.append(&op.size, sizeof op.size) && out.append(bytes.data + (uintptr_t)op.data, op.size);
    }
    return ok ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result OpQueue::load_state(Reader& r) {
    if (ops.size || bytes.size) return AGES_ERR_STATE;
    const uint32_t n = r.u32();
    uint64_t append_end = 0;
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        const uint32_t kind = r.u32();
        const uint64_t offset = r.u64(), size = r.u64();
        const uint8_t* data = r.bytes(size);
        if (!r.ok || !size || (kind != AGES_REPLAY_OP_APPEND && kind != AGES_REPLAY_OP_PATCH) ||
            offset > (1ull << 62) || (kind == AGES_REPLAY_OP_APPEND && offset < append_end))
            return AGES_ERR_CORRUPT_DATA;
        if (kind == AGES_REPLAY_OP_APPEND) append_end = offset + size;
        const ages_result res = queue_op(*this, kind, offset, data, size);
        if (res != AGES_OK) return res;
    }
    return r.ok ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

// ---- ContainerWriter --------------------------------------------------------

void ContainerWriter::release() {
    index.release();
    markers.release();
    marker_slots.release();
    segments.release();
    names.release();
    scratch.release();
    open = false;
}

ages_result ContainerWriter::begin(const ages_host_api* h, ByteSink* s, const ages_replay_file_summary& sum,
                                   const ages_replay_head_fixed& head, const char* const* strings,
                                   const uint32_t* lens, uint32_t string_count) {
    if (!h || !s) return AGES_ERR_INVALID_ARG;
    release();
    host = h;
    sink = s;
    index.b.host = markers.b.host = marker_slots.b.host = segments.b.host = names.host = scratch.host = h;
    summary = sum;
    summary.flags &= ~(AGES_REPLAY_FILEF_FINALIZED | AGES_REPLAY_FILEF_ENCRYPTED);
    summary.flags |= AGES_REPLAY_FILEF_LIVE;
    summary.duration_us = summary.stream_bytes = summary.index_offset = 0;
    summary.chunk_count = 1;
    memset(summary._reserved, 0, sizeof summary._reserved);
    summary.friendly_name[sizeof summary.friendly_name - 1] = 0;
    summary_seal(summary);
    next_seq = 0;
    last_data_end_us = data_bytes = 0;

    Buf payload;
    payload.host = h;
    ages_replay_head_fixed f = head;
    f.flags = summary.flags & ~AGES_REPLAY_FILEF_LIVE;
    ages_result r = head_write(f, strings, lens, string_count, payload);
    if (r == AGES_OK)
        r = chunk_encode(h, AGES_REPLAY_CHUNK_HEAD, payload.data, payload.size, 0, 0, 0, 0, true, scratch);
    payload.release();
    if (r != AGES_OK) return r;
    ages_replay_index_entry e{AGES_REPLAY_CHUNK_HEAD, 0, kSummarySize, 0, 0};
    if (!index.push(e)) return AGES_ERR_OUT_OF_MEMORY;
    r = sink->append(0, &summary, sizeof summary);
    if (r == AGES_OK) r = sink->append(kSummarySize, scratch.data, scratch.size);
    if (r != AGES_OK) return r;
    end_offset = kSummarySize + scratch.size;
    next_seq = 1;
    open = true;
    return AGES_OK;
}

// Appends the encoded chunk in `scratch` and records it in the index.
static ages_result append_chunk(ContainerWriter& w) {
    ages_replay_chunk_header h;
    memcpy(&h, w.scratch.data, sizeof h);
    const ages_replay_index_entry e{h.type, h.seq, w.end_offset, h.time_start_us, h.time_end_us};
    if (!w.index.push(e)) return AGES_ERR_OUT_OF_MEMORY;
    const ages_result r = w.sink->append(w.end_offset, w.scratch.data, w.scratch.size);
    if (r != AGES_OK) { w.index.b.size -= sizeof e; return r; }
    w.end_offset += w.scratch.size;
    w.next_seq += 1;
    w.summary.chunk_count = w.next_seq;
    return AGES_OK;
}

ages_result ContainerWriter::write_chunk(uint32_t type, const void* payload, uint64_t size, uint64_t t0_us,
                                         uint64_t t1_us, int32_t level, bool no_compress, uint32_t* out_seq) {
    if (!open) return AGES_ERR_STATE;
    if (type == 0 || type == AGES_REPLAY_CHUNK_HEAD || type == AGES_REPLAY_CHUNK_INDX ||
        type == AGES_REPLAY_CHUNK_VOID)
        return AGES_ERR_INVALID_ARG;
    if (type == AGES_REPLAY_CHUNK_DATA && t0_us < last_data_end_us) return AGES_ERR_INVALID_ARG;
    if (next_seq >= kMaxWrittenChunks - 1) return AGES_ERR_STATE;
    scratch.clear();
    ages_result r = chunk_encode(host, type, payload, size, t0_us, t1_us, next_seq, level, no_compress, scratch);
    if (r != AGES_OK) return r;
    const uint32_t seq = next_seq;
    r = append_chunk(*this);
    if (r != AGES_OK) return r;
    if (type == AGES_REPLAY_CHUNK_DATA) { last_data_end_us = t1_us; data_bytes += size; }
    if (out_seq) *out_seq = seq;
    return AGES_OK;
}

ages_result ContainerWriter::set_marker(const ages_replay_marker_prefix& prefix, const char* name,
                                        const char* group, const char* meta, const void* data, int32_t level) {
    if (!open) return AGES_ERR_STATE;
    ages_replay_marker_prefix p = prefix;
    p._pad0 = 0;
    if (p.time_end_us < p.time_start_us) p.time_end_us = p.time_start_us;
    if (!name || p.name_len == 0 || p.name_len > AGES_REPLAY_MAX_STRING_BYTES ||
        p.group_len > AGES_REPLAY_MAX_STRING_BYTES || p.meta_len > AGES_REPLAY_MAX_STRING_BYTES ||
        p.data_size > AGES_REPLAY_MAX_MARKER_BYTES || (p.group_len && !group) || (p.meta_len && !meta) ||
        (p.data_size && !data))
        return AGES_ERR_INVALID_ARG;

    Buf payload;
    payload.host = host;
    ages_result r = AGES_ERR_OUT_OF_MEMORY;
    const uint32_t name_id = name_id_of(name, p.name_len);
    uint32_t found = UINT32_MAX;
    for (uint32_t i = 0; i < markers.count(); ++i)
        if (markers[i].name_id == name_id && marker_slots[i].name_len == p.name_len &&
            memcmp(names.data + marker_slots[i].name_off, name, p.name_len) == 0) {
            found = i;
            break;
        }

    do {
        if (!payload.append(&p, sizeof p) || !payload.append(name, p.name_len) ||
            !payload.append(group, p.group_len) || !payload.append(meta, p.meta_len) ||
            !payload.append(data, p.data_size))
            break;
        const uint32_t seq = found == UINT32_MAX ? next_seq : index[markers[found].chunk].seq;
        scratch.clear();
        r = chunk_encode(host, AGES_REPLAY_CHUNK_MARK, payload.data, payload.size, p.time_start_us,
                         p.time_end_us, seq, level, false, scratch);
        if (r != AGES_OK) break;
        ages_replay_chunk_header h;
        memcpy(&h, scratch.data, sizeof h);

        if (found != UINT32_MAX) {
            const uint32_t old_disk = marker_slots[found].disk_size;
            // VOID here means an earlier append failed after clearing the chunk: append again.
            const bool cleared = index[markers[found].chunk].type == AGES_REPLAY_CHUNK_VOID;
            bool fits = !cleared && pad8(h.disk_size) == pad8(old_disk); // the next chunk does not move
            if (!cleared && !fits && payload.size <= old_disk) {         // raw, zero-padded to the old size
                scratch.clear();
                if (!payload.resize(old_disk)) { r = AGES_ERR_OUT_OF_MEMORY; break; }
                r = chunk_encode(host, AGES_REPLAY_CHUNK_MARK, payload.data, payload.size, p.time_start_us,
                                 p.time_end_us, seq, level, true, scratch);
                if (r != AGES_OK) break;
                memcpy(&h, scratch.data, sizeof h);
                fits = true;
            }
            if (fits) {
                ages_replay_index_entry& e = index[markers[found].chunk];
                r = sink->patch(e.offset, scratch.data, scratch.size);
                if (r == AGES_OK) {
                    e.time_start_us = p.time_start_us;
                    e.time_end_us = p.time_end_us;
                    markers[found].prefix = p;
                    markers[found].group_id = name_id_of(group, p.group_len);
                    marker_slots[found].disk_size = h.disk_size;
                }
                // NOT_FOUND: a ring no longer holds the old chunk, so append it afresh.
                if (r != AGES_ERR_NOT_FOUND) break;
            }
            // Cannot replace in place: clear the old chunk, then append under a new seq.
            h.seq = next_seq;
            memcpy(scratch.data, &h, sizeof h);
        }
        if (next_seq >= kMaxWrittenChunks - 1) { r = AGES_ERR_STATE; break; }

        MarkerSlot slot{h.disk_size, (uint32_t)names.size, p.name_len};
        if (found == UINT32_MAX) {
            // Reserve first, so nothing can fail after the chunk is written.
            if (!markers.b.reserve(markers.b.size + sizeof(MarkerInfo)) ||
                !marker_slots.b.reserve(marker_slots.b.size + sizeof slot) || !names.append(name, p.name_len)) {
                r = AGES_ERR_OUT_OF_MEMORY;
                break;
            }
        } else {
            ages_replay_index_entry& old = index[markers[found].chunk];
            const uint32_t void_type = AGES_REPLAY_CHUNK_VOID;
            r = sink->patch(old.offset, &void_type, sizeof void_type);
            if (r != AGES_OK && r != AGES_ERR_NOT_FOUND) break;
            old.type = AGES_REPLAY_CHUNK_VOID;
        }
        const uint32_t chunk = index.count();
        r = append_chunk(*this);
        if (r != AGES_OK) break;
        MarkerInfo m{p, chunk, name_id, name_id_of(group, p.group_len)};
        if (found == UINT32_MAX) {
            markers.push(m);
            marker_slots.push(slot);
        } else {
            markers[found] = m;
            marker_slots[found].disk_size = slot.disk_size;
        }
    } while (false);
    payload.release();
    return r;
}

ages_result ContainerWriter::add_segment(uint64_t time_us, const char* name) {
    if (!open) return AGES_ERR_STATE;
    if (!name) return AGES_ERR_INVALID_ARG;
    const size_t len = strlen(name);
    if (len > AGES_REPLAY_MAX_STRING_BYTES || segments.count() >= AGES_REPLAY_MAX_SEGMENTS)
        return AGES_ERR_INVALID_ARG;
    const Segment s{time_us, (uint32_t)names.size, (uint32_t)len};
    if (!names.append(name, len) || !segments.push(s)) return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

ages_result ContainerWriter::update_summary(uint64_t duration_us, uint64_t stream_bytes) {
    if (!open) return AGES_ERR_STATE;
    summary.duration_us = duration_us;
    summary.stream_bytes = stream_bytes;
    summary_seal(summary);
    return sink->patch(0, &summary, sizeof summary);
}

ages_result ContainerWriter::finalize(uint64_t duration_us) {
    if (!open) return AGES_ERR_STATE;
    Buf payload;
    payload.host = host;
    ages_result r = index_encode(index.data(), index.count(), segments.data(), segments.count(), names.data, payload);
    if (r == AGES_OK) {
        scratch.clear();
        r = chunk_encode(host, AGES_REPLAY_CHUNK_INDX, payload.data, payload.size, 0, 0, next_seq, 0, true, scratch);
    }
    payload.release();
    if (r != AGES_OK) return r;
    r = sink->append(end_offset, scratch.data, scratch.size);
    if (r != AGES_OK) return r;
    summary.index_offset = end_offset;
    end_offset += scratch.size;
    next_seq += 1;
    open = false;
    summary.chunk_count = next_seq;
    summary.flags = (summary.flags & ~AGES_REPLAY_FILEF_LIVE) | AGES_REPLAY_FILEF_FINALIZED;
    summary.duration_us = duration_us;
    summary.stream_bytes = data_bytes;
    summary_seal(summary);
    return sink->patch(0, &summary, sizeof summary);
}

// Fields are written one by one: no struct padding reaches the blob.
ages_result ContainerWriter::save_state(Buf& out) const {
    const uint8_t is_open = open ? 1 : 0;
    const uint32_t counts[4] = {index.count(), markers.count(), segments.count(), (uint32_t)names.size};
    bool ok = out.append(&summary, sizeof summary) && out.append(&end_offset, 8) && out.append(&next_seq, 4) &&
              out.append(&is_open, 1) && out.append(&last_data_end_us, 8) && out.append(&data_bytes, 8) &&
              out.append(counts, sizeof counts) && out.append(index.b.data, index.b.size) &&
              out.append(names.data, names.size);
    for (uint32_t i = 0; i < markers.count() && ok; ++i) {
        const MarkerInfo& m = markers[i];
        ok = out.append(&m.prefix, sizeof m.prefix) && out.append(&m.chunk, 4) && out.append(&m.name_id, 4) &&
             out.append(&m.group_id, 4) && out.append(&marker_slots[i], sizeof(MarkerSlot));
    }
    for (uint32_t i = 0; i < segments.count() && ok; ++i)
        ok = out.append(&segments[i], sizeof(Segment));
    return ok ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result ContainerWriter::load_state(const ages_host_api* h, ByteSink* s, Reader& r) {
    if (!h || !s) return AGES_ERR_INVALID_ARG;
    release();
    host = h;
    sink = s;
    index.b.host = markers.b.host = marker_slots.b.host = segments.b.host = names.host = scratch.host = h;
    const uint8_t* sum = r.bytes(sizeof summary);
    if (sum) memcpy(&summary, sum, sizeof summary);
    end_offset = r.u64();
    next_seq = r.u32();
    const uint8_t is_open = r.u8();
    last_data_end_us = r.u64();
    data_bytes = r.u64();
    const uint32_t entries = r.u32(), marks = r.u32(), segs = r.u32(), name_bytes = r.u32();
    if (!r.ok || is_open > 1 || next_seq > kMaxWrittenChunks || entries > next_seq || marks > entries ||
        segs > AGES_REPLAY_MAX_SEGMENTS || end_offset < kSummarySize || end_offset > (1ull << 62) || (end_offset & 7))
        return AGES_ERR_CORRUPT_DATA;
    const uint8_t* ix = r.bytes((uint64_t)entries * sizeof(ages_replay_index_entry));
    const uint8_t* nm = r.bytes(name_bytes);
    if (!r.ok) return AGES_ERR_CORRUPT_DATA;
    if (!index.b.append(ix, (uint64_t)entries * sizeof(ages_replay_index_entry)) || !names.append(nm, name_bytes))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < entries; ++i)
        if (index[i].offset < kSummarySize || index[i].offset >= end_offset || index[i].seq >= next_seq ||
            (i && (index[i].offset <= index[i - 1].offset || index[i].seq <= index[i - 1].seq)))
            return AGES_ERR_CORRUPT_DATA;
    const auto name_ok = [&](uint32_t off, uint32_t len) {
        return len <= AGES_REPLAY_MAX_STRING_BYTES && off <= name_bytes && len <= name_bytes - off;
    };
    for (uint32_t i = 0; i < marks; ++i) {
        MarkerInfo m{};
        MarkerSlot slot{};
        const uint8_t* p = r.bytes(sizeof m.prefix);
        if (p) memcpy(&m.prefix, p, sizeof m.prefix);
        m.chunk = r.u32();
        m.name_id = r.u32();
        m.group_id = r.u32();
        slot.disk_size = r.u32();
        slot.name_off = r.u32();
        slot.name_len = r.u32();
        if (!r.ok || m.chunk >= entries || slot.disk_size > AGES_REPLAY_MAX_CHUNK_BYTES ||
            !name_ok(slot.name_off, slot.name_len) ||
            end_offset - index[m.chunk].offset < kChunkHeaderSize + pad8(slot.disk_size))
            return AGES_ERR_CORRUPT_DATA;
        if (!markers.push(m) || !marker_slots.push(slot)) return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t i = 0; i < segs; ++i) {
        Segment g{};
        g.time_us = r.u64();
        g.name_off = r.u32();
        g.name_len = r.u32();
        if (!r.ok || !name_ok(g.name_off, g.name_len)) return AGES_ERR_CORRUPT_DATA;
        if (!segments.push(g)) return AGES_ERR_OUT_OF_MEMORY;
    }
    open = is_open != 0;
    return AGES_OK;
}

// ---- ContainerReader --------------------------------------------------------

namespace {
enum : uint32_t { kIdle, kSummary, kIndexHeader, kIndexBody, kScan, kHead, kPrefixes, kDone };
}

void ContainerReader::release() {
    head_release(head);
    chunks.release();
    keyframes.release();
    markers.release();
    data_chunks.release();
    segments.release();
    segment_names.release();
    marker_name_offs.release();
    marker_names.release();
    scratch.release();
    memset(&summary, 0, sizeof summary);
    src = nullptr;
    store = nullptr;
    scan_offset = 0;
    next_seq = prefix_next = 0;
    phase = kIdle;
    finalized = refreshing = false;
}

static void set_hosts(ContainerReader& r, const ages_host_api* h) {
    r.host = h;
    r.chunks.b.host = r.keyframes.b.host = r.markers.b.host = r.data_chunks.b.host = r.segments.b.host =
        r.segment_names.host = r.marker_name_offs.b.host = r.marker_names.host = r.scratch.host = h;
}

ages_result ContainerReader::open(const ages_host_api* h, ByteSource* s) {
    if (!h || !s) return AGES_ERR_INVALID_ARG;
    // Continue a pending open of the same source; anything else starts over.
    if (phase == kIdle || phase == kDone || src != s || store) {
        release();
        set_hosts(*this, h);
        src = s;
        phase = kSummary;
    }
    const ages_result r = advance_open();
    if (r != AGES_OK && r != AGES_REPLAY_PENDING) release();
    return r;
}

ages_result ContainerReader::advance_open() {
    const uint8_t* p = nullptr;
    ages_result r;
    if (phase == kSummary) {
        if (src->known_size() && src->known_size() < kSummarySize) return AGES_ERR_CORRUPT_DATA;
        r = src->get(0, kSummarySize, priority, &p);
        if (r != AGES_OK) return r == AGES_ERR_NOT_FOUND ? AGES_ERR_CORRUPT_DATA : r;
        r = summary_parse(p, &summary);
        if (r != AGES_OK) return r;
        finalized = (summary.flags & AGES_REPLAY_FILEF_FINALIZED) != 0;
        if (finalized) {
            phase = kIndexHeader;
        } else {
            phase = kScan;
            scan_offset = kSummarySize;
            next_seq = 0;
        }
    }
    if (phase == kIndexHeader) {
        const uint64_t at = summary.index_offset, known = src->known_size();
        if ((at & 7) || (known && (at > known || known - at < kChunkHeaderSize))) return AGES_ERR_CORRUPT_DATA;
        r = src->get(at, kChunkHeaderSize, priority, &p);
        if (r != AGES_OK) return r == AGES_ERR_NOT_FOUND ? AGES_ERR_CORRUPT_DATA : r;
        memcpy(&index_header, p, sizeof index_header);
        if (!chunk_header_valid(index_header) || index_header.type != AGES_REPLAY_CHUNK_INDX ||
            (known && known - at - kChunkHeaderSize < index_header.disk_size))
            return AGES_ERR_CORRUPT_DATA;
        phase = kIndexBody;
    }
    if (phase == kIndexBody) {
        r = src->get(summary.index_offset + kChunkHeaderSize, index_header.disk_size, priority, &p);
        if (r != AGES_OK) return r == AGES_ERR_NOT_FOUND ? AGES_ERR_CORRUPT_DATA : r;
        if (crc32(p, index_header.disk_size) != index_header.crc32) return AGES_ERR_CORRUPT_DATA;
        Array<ages_replay_index_entry> entries;
        entries.b.host = host;
        r = index_decode(p, index_header.disk_size, summary.index_offset, index_header.seq, entries, segments,
                         segment_names);
        // Sizes, flags and CRC come from each chunk header when it is first loaded.
        for (uint32_t i = 0; r == AGES_OK && i < entries.count(); ++i) {
            const ages_replay_index_entry& e = entries[i];
            const ChunkInfo c{e.type, 0, 0, 0, e.offset, e.time_start_us, e.time_end_us, e.seq, 0};
            r = add_chunk(c);
        }
        entries.release();
        if (r != AGES_OK) return r;
        scan_offset = summary.index_offset;
        next_seq = index_header.seq + 1;
        phase = kHead;
    }
    if (phase == kScan) {
        r = scan();
        if (r != AGES_OK) return r;
        phase = kHead;
    }
    if (phase == kHead) {
        if (!chunks.count() || chunks[0].type != AGES_REPLAY_CHUNK_HEAD) return AGES_ERR_CORRUPT_DATA;
        Buf payload;
        payload.host = host;
        r = load_chunk(0, payload);
        if (r == AGES_OK) r = head_parse(host, payload.data, payload.size, head);
        payload.release();
        if (r != AGES_OK) return r;
        prefix_next = 1;
        phase = kPrefixes;
    }
    if (phase == kPrefixes) {
        r = read_prefixes();
        if (r != AGES_OK) return r;
        phase = kDone;
    }
    return AGES_OK;
}

ages_result ContainerReader::add_chunk(const ChunkInfo& c) {
    if (chunks.count() >= AGES_REPLAY_MAX_CHUNKS) return AGES_ERR_CORRUPT_DATA;
    // Exactly one HEAD, first.
    if ((c.type == AGES_REPLAY_CHUNK_HEAD) != (chunks.count() == 0)) return AGES_ERR_CORRUPT_DATA;
    const bool data = c.type == AGES_REPLAY_CHUNK_DATA;
    if (data && data_chunks.count() && c.time_start_us < chunks[data_chunks[data_chunks.count() - 1]].time_end_us)
        return AGES_ERR_CORRUPT_DATA; // overlapping or unsorted DATA ranges
    const uint32_t i = chunks.count();
    if ((data && !data_chunks.push(i))) return AGES_ERR_OUT_OF_MEMORY;
    if (!chunks.push(c)) {
        if (data) data_chunks.b.size -= sizeof(uint32_t);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

// Reads chunk headers from scan_offset. Stops (AGES_OK) at the first invalid header, a short
// read (a torn tail) or the INDX chunk; scan_offset stays there for the next refresh().
ages_result ContainerReader::scan() {
    for (;;) {
        const uint64_t known = src->known_size();
        if (known && (known < scan_offset || known - scan_offset < kChunkHeaderSize)) return AGES_OK;
        const uint8_t* p = nullptr;
        ages_result r = src->get(scan_offset, kChunkHeaderSize, priority, &p);
        if (r == AGES_ERR_NOT_FOUND) return AGES_OK;
        if (r != AGES_OK) return r;
        ages_replay_chunk_header h;
        memcpy(&h, p, sizeof h);
        if (!chunk_header_valid(h) || h.seq != next_seq || next_seq >= AGES_REPLAY_MAX_CHUNKS) return AGES_OK;
        if (known) {
            if (known - scan_offset - kChunkHeaderSize < h.disk_size) return AGES_OK;
        } else if (h.disk_size) {
            r = src->get(scan_offset + kChunkHeaderSize + h.disk_size - 1, 1, priority, &p);
            if (r == AGES_ERR_NOT_FOUND) return AGES_OK;
            if (r != AGES_OK) return r;
        }
        if (h.type == AGES_REPLAY_CHUNK_INDX) {
            // The writer finalized the file since it was opened.
            finalized = true;
            summary.index_offset = scan_offset;
            summary.flags = (summary.flags & ~AGES_REPLAY_FILEF_LIVE) | AGES_REPLAY_FILEF_FINALIZED;
            return AGES_OK;
        }
        if (h.type != AGES_REPLAY_CHUNK_VOID) {
            const ChunkInfo c{h.type,          h.flags,         h.disk_size, h.mem_size, scan_offset,
                              h.time_start_us, h.time_end_us,   h.seq,       h.crc32};
            r = add_chunk(c);
            if (r != AGES_OK) return r;
        }
        scan_offset += kChunkHeaderSize + pad8(h.disk_size);
        next_seq += 1;
    }
}

static uint32_t first_data_seq_after(const ContainerReader& r, uint32_t seq) {
    uint32_t lo = 0, hi = r.data_chunks.count();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (r.chunks[r.data_chunks[mid]].seq > seq) hi = mid;
        else lo = mid + 1;
    }
    return lo < r.data_chunks.count() ? r.chunks[r.data_chunks[lo]].seq : UINT32_MAX;
}

static ages_result add_marker(ContainerReader& rd, uint32_t chunk, const MarkerView& v) {
    const uint32_t name_id = name_id_of(v.name, v.prefix.name_len);
    const MarkerInfo m{v.prefix, chunk, name_id, name_id_of(v.group, v.prefix.group_len)};
    // During a live refresh a re-set marker arrives as a new chunk: it replaces the old one.
    if (rd.refreshing)
        for (uint32_t i = 0; i < rd.markers.count(); ++i) {
            const uint8_t* s = rd.marker_names.data + rd.marker_name_offs[i];
            if (rd.markers[i].name_id == name_id && s[0] == v.prefix.name_len && memcmp(s + 1, v.name, s[0]) == 0) {
                rd.markers[i] = m;
                return AGES_OK;
            }
        }
    const uint32_t off = (uint32_t)rd.marker_names.size;
    const uint8_t len = (uint8_t)v.prefix.name_len;
    if (!rd.marker_names.append(&len, 1) || !rd.marker_names.append(v.name, len) ||
        !rd.marker_name_offs.push(off) || !rd.markers.push(m))
        return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

// Reads the KEYF prefixes (header + 32 bytes each) and the markers of chunks not yet visited.
ages_result ContainerReader::read_prefixes() {
    constexpr uint64_t kPrefixSpan = kChunkHeaderSize + sizeof(ages_replay_keyframe_prefix);
    for (; prefix_next < chunks.count(); ++prefix_next) {
        const ChunkInfo c = chunks[prefix_next];
        if (c.type == AGES_REPLAY_CHUNK_KEYF) {
            const uint64_t known = src->known_size();
            if (known && (known < c.offset || known - c.offset < kPrefixSpan)) return AGES_ERR_CORRUPT_DATA;
            const uint8_t* p = nullptr;
            const ages_result r = src->get(c.offset, kPrefixSpan, priority, &p);
            if (r != AGES_OK) return r == AGES_ERR_NOT_FOUND ? AGES_ERR_CORRUPT_DATA : r;
            ages_replay_chunk_header h;
            memcpy(&h, p, sizeof h);
            KeyframeInfo k;
            memcpy(&k.prefix, p + kChunkHeaderSize, sizeof k.prefix);
            k.chunk = prefix_next;
            if (!chunk_header_valid(h) || h.type != c.type || h.seq != c.seq || h.time_start_us != c.time_start_us ||
                h.disk_size < sizeof k.prefix || h.mem_size < sizeof k.prefix ||
                !keyframe_valid(k.prefix, c.seq, c.time_start_us, keyframes, first_data_seq_after(*this, c.seq)))
                return AGES_ERR_CORRUPT_DATA;
            if (!keyframes.push(k)) return AGES_ERR_OUT_OF_MEMORY;
        } else if (c.type == AGES_REPLAY_CHUNK_MARK) {
            Buf payload;
            payload.host = host;
            ages_result r = load_chunk(prefix_next, payload);
            MarkerView v;
            if (r == AGES_OK) r = marker_parse(payload.data, payload.size, &v);
            if (r == AGES_OK) r = add_marker(*this, prefix_next, v);
            payload.release();
            if (r != AGES_OK) return r;
        }
    }
    return AGES_OK;
}

ages_result ContainerReader::refresh() {
    if (phase != kDone) return AGES_ERR_STATE;
    if (store) return sync_store();
    refreshing = true;
    if (!finalized) {
        const ages_result r = scan();
        if (r != AGES_OK) return r;
    }
    return read_prefixes();
}

ages_result ContainerReader::load_chunk(uint32_t i, Buf& out) {
    if (!src || i >= chunks.count()) return AGES_ERR_INVALID_ARG;
    if (!out.host) out.host = host;
    // A second pass happens when the header says the chunk is longer than what was asked for.
    for (int attempt = 0; attempt < 3; ++attempt) {
        const ChunkInfo c = chunks[i];
        uint64_t want = kChunkHeaderSize + c.disk_size;
        if (!c.disk_size) { // from the index: the chunk ends at or before the next one
            const uint64_t end = i + 1 < chunks.count() ? chunks[i + 1].offset
                                 : finalized            ? summary.index_offset
                                                        : scan_offset;
            if (end < c.offset + kChunkHeaderSize) return AGES_ERR_CORRUPT_DATA;
            want = end - c.offset <= kMaxChunkSpan ? end - c.offset : kChunkHeaderSize;
        }
        const uint64_t known = src->known_size();
        if (known) {
            if (known < c.offset || known - c.offset < kChunkHeaderSize) return AGES_ERR_CORRUPT_DATA;
            if (want > known - c.offset) want = known - c.offset;
        }
        const uint8_t* p = nullptr;
        const ages_result r = src->get(c.offset, want, priority, &p);
        if (r != AGES_OK) return r;
        ages_replay_chunk_header h;
        memcpy(&h, p, sizeof h);
        // A marker may have been replaced in place (new times and size) since it was listed.
        if (!chunk_header_valid(h) || h.type != c.type || h.seq != c.seq ||
            (c.type != AGES_REPLAY_CHUNK_MARK &&
             (h.time_start_us != c.time_start_us || h.time_end_us != c.time_end_us)))
            return AGES_ERR_CORRUPT_DATA;
        ChunkInfo& cached = chunks[i];
        cached.flags = h.flags;
        cached.disk_size = h.disk_size;
        cached.mem_size = h.mem_size;
        cached.crc32 = h.crc32;
        if (kChunkHeaderSize + h.disk_size > want) {
            if (known && known - c.offset - kChunkHeaderSize < h.disk_size) return AGES_ERR_CORRUPT_DATA;
            if (!h.disk_size) return AGES_ERR_CORRUPT_DATA;
            continue;
        }
        return chunk_payload_decode(host, h, p + kChunkHeaderSize, out);
    }
    return AGES_ERR_CORRUPT_DATA;
}

ages_result ContainerReader::open_store(const ages_host_api* h, MemoryStore* s) {
    if (!h || !s) return AGES_ERR_INVALID_ARG;
    release();
    set_hosts(*this, h);
    store = s;
    src = s->as_source();
    phase = kDone;
    const ages_result r = sync_store();
    if (r != AGES_OK) release();
    return r;
}

// Rebuilds the tables from the store's chunk list.
ages_result ContainerReader::sync_store() {
    const uint8_t* p = store->at(0, kSummarySize);
    if (!p) return AGES_ERR_STATE; // nothing recorded yet
    ages_result r = summary_parse(p, &summary);
    if (r != AGES_OK) return r;
    finalized = (summary.flags & AGES_REPLAY_FILEF_FINALIZED) != 0;
    chunks.b.clear();
    data_chunks.b.clear();
    keyframes.b.clear();
    markers.b.clear();
    marker_name_offs.b.clear();
    marker_names.clear();
    segments.b.clear();
    segment_names.clear();
    if (!segments.b.append(store->segments.b.data, store->segments.b.size) ||
        !segment_names.append(store->segment_names.data, store->segment_names.size))
        return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < store->chunks.count(); ++i) {
        const ChunkInfo& c = store->chunks[i];
        if (c.type == AGES_REPLAY_CHUNK_VOID || c.type == AGES_REPLAY_CHUNK_INDX) continue;
        r = add_chunk(c);
        if (r != AGES_OK) return r;
    }
    scan_offset = store->end_offset();
    if (!chunks.count() || chunks[0].type != AGES_REPLAY_CHUNK_HEAD) return AGES_ERR_STATE;
    Buf payload;
    payload.host = host;
    r = load_chunk(0, payload);
    if (r == AGES_OK) r = head_parse(host, payload.data, payload.size, head);
    payload.release();
    if (r != AGES_OK) return r;
    prefix_next = 1;
    refreshing = false;
    return read_prefixes();
}

int32_t ContainerReader::keyframe_at_or_before(uint64_t t_us) const {
    uint32_t lo = 0, hi = keyframes.count();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (keyframes[mid].prefix.time_us <= t_us) lo = mid + 1;
        else hi = mid;
    }
    return (int32_t)lo - 1;
}

int32_t ContainerReader::data_chunk_for(uint64_t t_us) const {
    uint32_t lo = 0, hi = data_chunks.count();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (chunks[data_chunks[mid]].time_end_us < t_us) lo = mid + 1;
        else hi = mid;
    }
    return lo < data_chunks.count() ? (int32_t)data_chunks[lo] : -1;
}

uint64_t ContainerReader::start_us() const {
    if (keyframes.count()) return keyframes[0].prefix.time_us;
    return data_chunks.count() ? chunks[data_chunks[0]].time_start_us : 0;
}

uint64_t ContainerReader::end_us() const {
    uint64_t end = start_us();
    if (data_chunks.count() && chunks[data_chunks[data_chunks.count() - 1]].time_end_us > end)
        end = chunks[data_chunks[data_chunks.count() - 1]].time_end_us;
    if (keyframes.count() && keyframes[keyframes.count() - 1].prefix.time_us > end)
        end = keyframes[keyframes.count() - 1].prefix.time_us;
    return end;
}

} // namespace replay
} // namespace ages
