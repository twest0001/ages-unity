// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/{Public/ReplayTypes.h,Private/ReplayTypes.cpp}
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
//
// replay_header: the file summary and the HEAD chunk, with their version gates.
#ifndef AGES_REPLAY_HEADER_HPP
#define AGES_REPLAY_HEADER_HPP

#include "ages/ages_replay_format.h"
#include "replay_internal.hpp"

namespace ages {
namespace replay {

// Sets magic, version, size and the CRC.
void summary_seal(ages_replay_file_summary& s);
// Validates 256 untrusted bytes. check_crc = false is for recover(), which rewrites the summary.
ages_result summary_parse(const void* bytes256, ages_replay_file_summary* out, bool check_crc = true);

bool space_is_sane(const ages_space& s);

// HEAD payload = ages_replay_head_fixed + strings. head.string_count is taken from `count`.
ages_result head_write(const ages_replay_head_fixed& head, const char* const* strings, const uint32_t* lens,
                       uint32_t count, Buf& out);
// Parses an untrusted HEAD payload. Strings in `out` are NUL-terminated copies.
ages_result head_parse(const ages_host_api* host, const void* payload, uint64_t size, HeadInfo& out);
void head_release(HeadInfo& head);

} // namespace replay
} // namespace ages

#endif
