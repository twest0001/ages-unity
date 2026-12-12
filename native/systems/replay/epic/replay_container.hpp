// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/NetworkReplayStreaming/LocalFileNetworkReplayStreaming/{Public/LocalFileNetworkReplayStreaming.h,Private/LocalFileNetworkReplayStreaming.cpp}
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
//
// replay_container: the chunked .agrp writer and reader (OpQueue, ContainerWriter,
// ContainerReader are declared in replay_internal.hpp) and the chunk-level helpers that the
// memory store, inspect and recover share, so every reader applies the same checks.
#ifndef AGES_REPLAY_CONTAINER_HPP
#define AGES_REPLAY_CONTAINER_HPP

#include "replay_header.hpp"

namespace ages {
namespace replay {

constexpr uint64_t kSummarySize = sizeof(ages_replay_file_summary);
constexpr uint64_t kChunkHeaderSize = sizeof(ages_replay_chunk_header);
constexpr uint64_t kMaxChunkSpan = kChunkHeaderSize + AGES_REPLAY_MAX_CHUNK_BYTES;
// An INDX chunk must itself fit in a chunk, which bounds how many chunks a file can have.
constexpr uint32_t kMaxWrittenChunks =
    (AGES_REPLAY_MAX_CHUNK_BYTES - 8 - AGES_REPLAY_MAX_SEGMENTS * (8 + 2 + AGES_REPLAY_MAX_STRING_BYTES)) /
    (uint32_t)sizeof(ages_replay_index_entry);

inline uint64_t pad8(uint64_t n) { return (n + 7) & ~7ull; }

// Size and flag limits of one chunk header (sequence numbers and ordering are the caller's).
bool chunk_header_valid(const ages_replay_chunk_header& h);
// Appends header + payload + padding to `out`, compressing as DESIGN 4.1 says.
ages_result chunk_encode(const ages_host_api* host, uint32_t type, const void* payload, uint64_t size,
                         uint64_t t0_us, uint64_t t1_us, uint32_t seq, int32_t level, bool no_compress, Buf& out);
// CRC-checks the on-disk payload and decompresses it into `out` (out.host must be set).
ages_result chunk_payload_decode(const ages_host_api* host, const ages_replay_chunk_header& h,
                                 const uint8_t* payload, Buf& out);

struct MarkerView {
    ages_replay_marker_prefix prefix;
    const char* name;   // not NUL-terminated
    const char* group;
    const char* meta;
    const uint8_t* data;
};
// Parses a decompressed MARK payload. Zero padding after the data is allowed (in-place replace).
ages_result marker_parse(const void* payload, uint64_t size, MarkerView* out);
uint32_t name_id_of(const char* s, uint32_t len); // ages_name_id over a counted string; 0 if empty

// Chain rules for keyframe `p` in the chunk with this seq and start time. `previous` holds the
// keyframes before it in file order; first_data_seq is the seq of the first DATA chunk after
// it (UINT32_MAX if none yet).
bool keyframe_valid(const ages_replay_keyframe_prefix& p, uint32_t seq, uint64_t t0_us,
                    const Array<KeyframeInfo>& previous, uint32_t first_data_seq);

// INDX payload. Entries of type VOID are left out.
ages_result index_encode(const ages_replay_index_entry* entries, uint32_t entry_count,
                         const ContainerWriter::Segment* segments, uint32_t segment_count,
                         const uint8_t* names, Buf& out);
// `index_offset` / `index_seq` are those of the INDX chunk: every entry must come before it.
ages_result index_decode(const void* payload, uint64_t size, uint64_t index_offset, uint32_t index_seq,
                         Array<ages_replay_index_entry>& entries, Array<ContainerWriter::Segment>& segments,
                         Buf& names);

} // namespace replay
} // namespace ages

#endif
