// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/{Public/ReplayTypes.h,Private/ReplayTypes.cpp}
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
//
// replay_header.cpp - see replay_header.hpp.
#include "replay_header.hpp"

#include <math.h>

namespace ages {
namespace replay {

static_assert(offsetof(ages_replay_file_summary, crc32) == 200, "summary CRC covers [0, 200)");

void summary_seal(ages_replay_file_summary& s) {
    s.magic = AGES_REPLAY_FILE_MAGIC;
    s.format_version = AGES_REPLAY_FORMAT_VERSION;
    s.summary_size = sizeof s;
    s.crc32 = crc32(&s, offsetof(ages_replay_file_summary, crc32));
}

ages_result summary_parse(const void* bytes256, ages_replay_file_summary* out, bool check_crc) {
    ages_replay_file_summary s;
    memcpy(&s, bytes256, sizeof s);
    if (s.magic != AGES_REPLAY_FILE_MAGIC) return AGES_ERR_CORRUPT_DATA;
    // Version before anything else: a newer format may move the other fields.
    if (s.format_version > AGES_REPLAY_FORMAT_VERSION) return AGES_ERR_VERSION;
    if (s.format_version == 0 || s.summary_size != sizeof s) return AGES_ERR_CORRUPT_DATA;
    if (check_crc && s.crc32 != crc32(&s, offsetof(ages_replay_file_summary, crc32))) return AGES_ERR_CORRUPT_DATA;
    if (s.flags & AGES_REPLAY_FILEF_ENCRYPTED) return AGES_ERR_CORRUPT_DATA;
    if (s.chunk_count > AGES_REPLAY_MAX_CHUNKS) return AGES_ERR_CORRUPT_DATA;
    if ((s.flags & AGES_REPLAY_FILEF_FINALIZED) && (s.index_offset < sizeof s || s.index_offset > (1ull << 62)))
        return AGES_ERR_CORRUPT_DATA;
    s.friendly_name[sizeof s.friendly_name - 1] = 0;
    *out = s;
    return AGES_OK;
}

static bool unit(const ages_vec3& v) {
    if (!__builtin_isfinite(v.x) || !__builtin_isfinite(v.y) || !__builtin_isfinite(v.z)) return false;
    return fabs((double)v.x * v.x + (double)v.y * v.y + (double)v.z * v.z - 1.0) <= 2e-3; // |v| within 1e-3
}
static bool orthogonal(const ages_vec3& a, const ages_vec3& b) {
    return fabs((double)a.x * b.x + (double)a.y * b.y + (double)a.z * b.z) <= 1e-3;
}

bool space_is_sane(const ages_space& s) {
    return s.version == AGES_SPACE_VERSION && unit(s.up) && unit(s.forward) && unit(s.right) &&
           orthogonal(s.up, s.forward) && orthogonal(s.up, s.right) && orthogonal(s.forward, s.right) &&
           (s.handedness == AGES_HANDED_LEFT || s.handedness == AGES_HANDED_RIGHT) &&
           __builtin_isfinite(s.meters_per_unit) && s.meters_per_unit > 0.0f;
}

ages_result head_write(const ages_replay_head_fixed& head, const char* const* strings, const uint32_t* lens,
                       uint32_t count, Buf& out) {
    if (count > AGES_REPLAY_MAX_STRINGS || (count && (!strings || !lens)) || !space_is_sane(head.space))
        return AGES_ERR_INVALID_ARG;
    ages_replay_head_fixed f = head;
    f.codec_version = AGES_REPLAY_CODEC_VERSION;
    f.string_count = count;
    f._pad0 = 0;
    f.space._pad0 = 0;
    if (!out.append(&f, sizeof f)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        if (lens[i] > AGES_REPLAY_MAX_STRING_BYTES || (lens[i] && !strings[i])) return AGES_ERR_INVALID_ARG;
        if (!put_str(out, strings[i], lens[i])) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

void head_release(HeadInfo& head) {
    head.strings.release();
    head.string_lens.release();
    head.storage.release();
    memset(&head.fixed, 0, sizeof head.fixed);
}

ages_result head_parse(const ages_host_api* host, const void* payload, uint64_t size, HeadInfo& out) {
    head_release(out);
    out.strings.b.host = out.string_lens.b.host = out.storage.host = host;
    if (size < sizeof out.fixed) return AGES_ERR_CORRUPT_DATA;
    ages_replay_head_fixed f;
    memcpy(&f, payload, sizeof f);
    if (f.codec_version > AGES_REPLAY_CODEC_VERSION) return AGES_ERR_VERSION;
    if (f.codec_version == 0 || f.string_count > AGES_REPLAY_MAX_STRINGS || !space_is_sane(f.space))
        return AGES_ERR_CORRUPT_DATA;

    // Two passes: check and measure, then copy, so `storage` never moves under the pointers.
    Reader r(static_cast<const uint8_t*>(payload) + sizeof f, size - sizeof f);
    uint64_t bytes = 0;
    for (uint32_t i = 0; i < f.string_count; ++i) {
        const char* s;
        uint32_t len;
        if (!r.str(&s, &len, AGES_REPLAY_MAX_STRING_BYTES)) return AGES_ERR_CORRUPT_DATA;
        bytes += len + 1;
    }
    if (r.remaining() != 0) return AGES_ERR_CORRUPT_DATA;
    if (!out.storage.reserve(bytes) || !out.strings.resize(f.string_count) || !out.string_lens.resize(f.string_count))
        return AGES_ERR_OUT_OF_MEMORY;
    r = Reader(static_cast<const uint8_t*>(payload) + sizeof f, size - sizeof f);
    const char zero = 0;
    for (uint32_t i = 0; i < f.string_count; ++i) {
        const char* s;
        uint32_t len;
        r.str(&s, &len, AGES_REPLAY_MAX_STRING_BYTES);
        out.strings[i] = reinterpret_cast<const char*>(out.storage.data + out.storage.size);
        out.string_lens[i] = len;
        out.storage.append(s, len); // reserved above
        out.storage.append(&zero, 1);
    }
    out.fixed = f;
    return AGES_OK;
}

} // namespace replay
} // namespace ages
