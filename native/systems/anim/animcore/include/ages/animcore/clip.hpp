// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Clip (ACLP) blobs: sampling, root motion, events, sync markers and the cooker.
// Nothing here allocates except clip_encode; the sampling calls are safe on any
// number of threads at once.
//
// Looping: duration = (frame_count - 1) / sample_rate, and a looping clip is
// expected to author its last frame equal to its first (root motion excepted).
//
// Playback intervals are described by (t0, t1, loops): the playhead went from
// clip time t0 to clip time t1, wrapping `loops` times (positive = forward past
// the end, negative = backward past the start). It moved forward if loops > 0,
// or loops == 0 and t1 >= t0.
#ifndef AGES_ANIMCORE_CLIP_HPP
#define AGES_ANIMCORE_CLIP_HPP

#include <stdint.h>

#include "ages/animcore/skeleton.hpp"
#include "ages/animcore/transform.hpp"

namespace ages {
namespace anim {

constexpr uint32_t kClipBlobVersion = 1;

struct ClipSyncMarker {
    float time;
    uint32_t name_id;
};

struct ClipEventHit {
    uint32_t event;  // index into ClipView::events
    int32_t phase;   // AGES_ANIM_EVENT_*
    float time;      // clip time at which it fired
};

struct ClipView {
    uint64_t content_hash = 0;
    uint64_t skeleton_hash = 0;
    float duration = 0.0f;
    float sample_rate = 0.0f;
    uint32_t frame_count = 0;
    uint32_t track_count = 0;
    uint32_t curve_count = 0;
    uint32_t event_count = 0;
    uint32_t sync_count = 0;
    uint32_t flags = 0;                    // AGES_CLIP_*
    int32_t root_motion_mode = 0;          // AGES_ROOT_MOTION_*
    int32_t root_motion_bone = -1;
    int32_t compression = 0;               // AGES_CLIP_COMPRESS_*
    float measured_max_error = 0.0f;       // host units
    uint64_t compressed_bytes = 0;         // transform + curve data
    const uint32_t* curve_name_ids = nullptr;      // [curve_count]
    const ages_clip_event* events = nullptr;       // [event_count], sorted by start_time
    const ClipSyncMarker* sync_markers = nullptr;  // [sync_count], sorted by time
    // [frame_count] root transform relative to frame 0, or null (no root motion).
    const ages_transform* root_track = nullptr;
    // Pose data: raw frames [frame_count * track_count], or an aligned ACL
    // compressed_tracks image; curves are raw floats. Private to the codecs.
    const ages_transform* raw_frames = nullptr;
    const float* raw_curves = nullptr;
    const void* acl_tracks = nullptr;
    // Event begin/end points sorted by time. Private to events_between.
    const void* edges = nullptr;
    uint32_t edge_count = 0;

    bool looping() const { return (flags & AGES_CLIP_LOOPING) != 0; }
    bool additive() const { return (flags & AGES_CLIP_ADDITIVE) != 0; }
    // t wrapped into [0, duration) when `wrap`, else clamped to [0, duration].
    float clamp_time(float t, bool wrap) const;

    // LOCAL pose [track_count] and curves [curve_count]; either may be null.
    void sample(float t, bool wrap, ages_transform* out_local, float* out_curves) const;

    // Root transform at clip time t (clamped), relative to frame 0.
    Transform root_at(float t) const;
    // Root-motion delta over a playback interval, in the root's space at t0.
    Transform root_motion(float t0, float t1, int32_t loops) const;

    // Writes up to `capacity` hits in playback order and returns how many there
    // are in total. An event exactly at t0 fires only if include_t0.
    uint32_t events_between(float t0, float t1, int32_t loops, bool include_t0,
                            ClipEventHit* out, uint32_t capacity) const;
};

ages_result clip_open(const void* blob, uint64_t size, ClipView* out);

// Cooks `desc` for `skeleton` into an ACLP blob. Uses host parallel_for if the
// host has one.
ages_result clip_encode(Host host, const SkeletonView& skeleton, const ages_clip_desc& desc,
                        const ages_writer* out);

}  // namespace anim
}  // namespace ages

#endif
