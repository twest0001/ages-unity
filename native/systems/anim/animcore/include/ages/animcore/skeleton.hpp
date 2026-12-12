// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Skeleton (ASKL) and bone mask (AMSK) blobs.
//
// A view is a bundle of pointers into a validated blob: cheap to copy, valid as
// long as the blob is. *_open fully validates untrusted bytes (16-byte aligned).
#ifndef AGES_ANIMCORE_SKELETON_HPP
#define AGES_ANIMCORE_SKELETON_HPP

#include <stdint.h>

#include "ages/ages_anim_types.h"
#include "ages/core/host.hpp"

namespace ages {
namespace anim {

constexpr uint32_t kSkeletonBlobVersion = 1;
constexpr uint32_t kMaskBlobVersion = 1;

struct SkeletonView {
    uint64_t content_hash = 0;
    uint32_t bone_count = 0;
    uint32_t root_count = 0;
    const int32_t* parents = nullptr;           // [bone_count]; parents[i] < i; -1 = root
    const uint32_t* name_ids = nullptr;         // [bone_count]; ages_name_id of the name
    const ages_transform* ref_local = nullptr;  // [bone_count]
    const ages_transform* ref_model = nullptr;  // [bone_count]
    const float* lengths = nullptr;             // [bone_count]; model distance to parent, 0 for roots
    const int32_t* depths = nullptr;            // [bone_count]; 0 for roots
    // Children of bone i: children[child_start[i] .. child_start[i] + child_count[i]), ascending.
    const uint32_t* child_start = nullptr;
    const uint32_t* child_count = nullptr;
    const int32_t* children = nullptr;
    const uint32_t* name_offsets = nullptr;     // [bone_count] into `names`
    const char* names = nullptr;                // NUL-terminated UTF-8 strings

    const char* name(uint32_t bone) const { return bone < bone_count ? names + name_offsets[bone] : ""; }
    int32_t find(uint32_t name_id) const;  // bone index or AGES_ANIM_NO_BONE
    // True if `bone` is `ancestor` or below it.
    bool is_descendant(int32_t bone, int32_t ancestor) const;
};

ages_result skeleton_open(const void* blob, uint64_t size, SkeletonView* out);
// Validates desc (unique non-empty names, parents[i] < i, bone count, finite
// reference pose, rotations normalized within 1e-3) and writes an ASKL blob.
ages_result skeleton_encode(Host host, const ages_skeleton_desc& desc, const ages_writer* out);

struct MaskView {
    uint64_t content_hash = 0;
    uint64_t skeleton_hash = 0;
    uint32_t bone_count = 0;
    const float* weights = nullptr;  // [bone_count], 0..1
};

ages_result mask_open(const void* blob, uint64_t size, MaskView* out);
ages_result mask_encode(Host host, const SkeletonView& skeleton, const float* weights, uint32_t bone_count,
                        const ages_writer* out);

}  // namespace anim
}  // namespace ages

#endif
