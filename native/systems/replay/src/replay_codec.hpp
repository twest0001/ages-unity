// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_codec.hpp - record and channel codec (AGES own code, MIT). The shared seam is in
// replay_internal.hpp (Image, apply_record, write_keyframe, apply_keyframe, encode_value,
// decode_value); this header adds the recorder-side writers. Spec: DESIGN.md 4.3, 4.5.
#ifndef AGES_REPLAY_CODEC_HPP
#define AGES_REPLAY_CODEC_HPP

#include "replay_internal.hpp"

namespace ages {
namespace replay {

static const uint32_t kMaxNameLen = AGES_REPLAY_MAX_STRING_BYTES;

inline uint32_t channel_row_bytes(const ages_replay_channel_desc& c) {
    return c.kind == AGES_REPLAY_CHANNEL_VARBYTES ? (uint32_t)sizeof(VarBlock*) : c.size;
}

// VARBYTES twin of encode_value / decode_value: enc, LEB new_len, then RAW bytes or XOR_RLE
// against the previous value zero-extended to new_len.
bool encode_var_value(Buf& out, const uint8_t* prev, uint32_t prev_len, const uint8_t* cur, uint32_t cur_len);

// A record is `u8 kind, LEB length, payload`. record_begin returns the payload offset
// (UINT64_MAX on failure); record_end inserts the length in front of the payload.
uint64_t record_begin(Buf& out, uint8_t kind);
bool record_end(Buf& out, uint64_t payload_at);

bool write_class_record(Buf& out, uint32_t class_index, const ClassDef& def);
bool write_spawn_record(Buf& out, uint32_t oid, const Slot& s);
bool write_despawn_record(Buf& out, uint32_t oid);
bool write_event_record(Buf& out, uint32_t oid_plus1, uint32_t name_id, uint32_t flags, const void* data, uint32_t size);
bool write_segment_record(Buf& out, uint32_t segment_index, const char* name, uint32_t len);

// STATE records from the staged values of one live slot. Both apply the values to the image,
// set written/dirty bits, clear staged_mask and the teleport flag, and add 0 or 1 to
// *io_records. They allocate nothing if `out` has state_bound() spare bytes and every
// staged VARBYTES value fits the image block (Image::reserve_var).
//   encode_slot_update: only channels that differ from the image, RAW or XOR_RLE.
//   encode_slot_spawn: every staged channel, RAW (the SPAWN record precedes it).
bool encode_slot_update(Image& img, uint32_t slot, Buf& out, uint32_t* io_records);
bool encode_slot_spawn(Image& img, uint32_t slot, Buf& out, uint32_t* io_records);
// Upper bound of the bytes either one appends (0 if nothing is staged).
uint64_t state_bound(Image& img, uint32_t slot);

} // namespace replay
} // namespace ages

#endif
