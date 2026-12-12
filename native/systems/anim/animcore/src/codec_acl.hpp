// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ACL 2.1 behind a plain interface (the only file that includes ACL).
#ifndef AGES_ANIMCORE_CODEC_ACL_HPP
#define AGES_ANIMCORE_CODEC_ACL_HPP

#include <stdint.h>

#include "ages/ages_anim_types.h"
#include "ages/core/array.hpp"

namespace ages {
namespace anim {

// LOCAL frames [frame_count * track_count] to an ACL compressed_tracks image.
// `safe` selects the highest compression level and half the error budget.
// *measured_error is the object-space error ACL reports at shell_distance.
ages_result acl_compress(Host host, const int32_t* parents, const ages_transform* frames, uint32_t track_count,
                         uint32_t frame_count, float sample_rate, float max_error, float shell_distance, bool safe,
                         Array<uint8_t>* out, float* measured_error);

// Structural bounds check of an untrusted image of `size` bytes with `available`
// readable bytes (>= size) from its start, so decompression cannot read outside.
bool acl_validate(const void* data, uint64_t size, uint64_t available, uint32_t track_count, uint32_t frame_count,
                  float sample_rate);

// Decompresses at `time` into out[track_count]. The image must be validated.
void acl_sample(const void* data, float time, ages_transform* out, uint32_t track_count);

// Zero bytes an image needs after it inside the blob (decompression reads ahead).
constexpr uint32_t kAclTailPadding = 512;

}  // namespace anim
}  // namespace ages

#endif
