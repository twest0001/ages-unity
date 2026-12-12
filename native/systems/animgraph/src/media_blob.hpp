// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Blob layouts of blend profiles, blend spaces and montages, and the views parsed
// from them once at register (Registry::attach). Offsets are from the blob start.
#ifndef AGES_ANIMGRAPH_MEDIA_BLOB_HPP
#define AGES_ANIMGRAPH_MEDIA_BLOB_HPP

#include <stdint.h>

#include "ages/animgraph/modules.hpp"

namespace ages {
namespace animgraph {

struct ProfileHeader {
    uint64_t skeleton_hash;
    int32_t mode;  // AGES_BLEND_PROFILE_*
    uint32_t entry_count;
    uint32_t bones_at, factors_at;
};
static_assert(sizeof(ProfileHeader) == 24, "ProfileHeader");

// A segment (1D: v[0], v[1]; v[2] == v[1]) or triangle between samples.
struct SpaceElement {
    uint32_t v[3];
    uint32_t _pad0;
};

struct SpaceHeader {
    uint64_t skeleton_hash;
    uint32_t dimensions;
    uint32_t flags;  // AGES_BLEND_SPACE_*
    ages_blend_axis axis_x, axis_y;
    float weight_speed;
    uint32_t sample_count;
    uint32_t element_count;
    uint32_t samples_at, elements_at;
    uint32_t _pad0;
};
static_assert(sizeof(SpaceHeader) == 88, "SpaceHeader");

struct MontageHeader {
    uint64_t skeleton_hash;
    ages_asset_id blend_in_profile, blend_out_profile;
    uint32_t flags;  // AGES_MONTAGE_*
    uint32_t group_name_id, sync_group;
    float duration, blend_in_time, blend_out_time, blend_out_trigger_time;
    int32_t blend_in_ease, blend_out_ease;
    uint32_t slot_track_count, segment_count, section_count, event_count;
    uint32_t slots_at, segments_at, sections_at, events_at;
    uint32_t _pad0;
};
static_assert(sizeof(MontageHeader) == 96, "MontageHeader");

struct ProfileView {
    const ProfileHeader* h;
    const int32_t* bones;
    const float* factors;
};
struct SpaceView {
    const SpaceHeader* h;
    const ages_blend_sample* samples;
    const SpaceElement* elements;
};
struct MontageView {
    const MontageHeader* h;
    const uint32_t* slots;
    const ages_montage_segment* segments;
    const ages_montage_section* sections;
    const ages_clip_event* events;  // sorted by start_time
};

bool profile_open(const void* blob, uint64_t size, ProfileView* out);
bool space_open(const void* blob, uint64_t size, SpaceView* out);
bool montage_open(const void* blob, uint64_t size, MontageView* out);

// The attached view of a prepared asset, or null if unknown or of another kind.
const ProfileView* find_profile(const anim::Registry& registry, ages_asset_id id);
const SpaceView* find_space(const anim::Registry& registry, ages_asset_id id);
const MontageView* find_montage(const anim::Registry& registry, ages_asset_id id);

}  // namespace animgraph
}  // namespace ages

#endif
