// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ACLP: ClipHeader right after ages_asset_header, then sections.
#include "ages/animcore/clip.hpp"

#include <stddef.h>
#include <string.h>

#include "ages/animcore/asset_blob.hpp"
#include "ages/animcore/space.hpp"
#include "codec_acl.hpp"

namespace ages {
namespace anim {
namespace {

struct ClipHeader {
    uint64_t skeleton_hash;
    uint64_t compressed_bytes;
    float duration, sample_rate, measured_max_error;
    uint32_t flags;
    uint32_t frame_count, track_count, curve_count, event_count, sync_count, edge_count;
    int32_t root_mode, root_bone, compression;
    uint32_t tracks, tracks_size;  // raw frames or the ACL image
    uint32_t curves, curve_names, events, sync, edges, root;
    uint32_t _pad0;
};

// Order at equal times: ends, then instants, then begins.
constexpr int32_t kEdgeEnd = 0, kEdgeInstant = 1, kEdgeBegin = 2;
struct Edge {
    float time;
    uint32_t event;
    int32_t kind;
};

constexpr uint32_t kMaxFrames = 1u << 20;
constexpr uint32_t kMaxEvents = 4096;
constexpr uint32_t kMaxLoops = 8;
constexpr uint32_t kClipFlags = AGES_CLIP_LOOPING | AGES_CLIP_ADDITIVE;

bool finite_transform(const ages_transform& t)
{
    return finitef(t.rot.x) && finitef(t.rot.y) && finitef(t.rot.z) && finitef(t.rot.w) && finitef(t.pos.x) &&
           finitef(t.pos.y) && finitef(t.pos.z) && finitef(t.scale.x) && finitef(t.scale.y) && finitef(t.scale.z);
}
bool valid_transform(const ages_transform& t)
{
    return finite_transform(t) && absf(dmath::sqrt(quat_dot(t.rot, t.rot)) - 1.0f) < 1e-3f;
}
bool valid_event(const ages_clip_event& e, float duration)
{
    if (e.kind < AGES_CLIP_EVENT_MARKER || e.kind > AGES_CLIP_EVENT_CONTACT) return false;
    for (float p : e.params)
        if (!finitef(p)) return false;
    return e.start_time >= 0.0f && e.end_time >= e.start_time && e.end_time <= duration;
}

// Key frames around clip time t (already clamped).
void frames_at(const ClipView& c, float t, uint32_t* i0, uint32_t* i1, float* alpha)
{
    const float f = t * c.sample_rate;
    uint32_t a = f > 0.0f ? uint32_t(f) : 0;
    if (a >= c.frame_count - 1) {
        *i0 = *i1 = c.frame_count - 1;
        *alpha = 0.0f;
        return;
    }
    *i0 = a;
    *i1 = a + 1;
    *alpha = saturate(f - float(a));
}

ages_transform lerp_frames(const ages_transform& a, const ages_transform& b, float t)
{
    return transform_blend(Transform::from(a), Transform::from(b), t).to_ages();
}

bool edge_before(const Edge& a, const Edge& b)
{
    if (a.time != b.time) return a.time < b.time;
    if (a.kind != b.kind) return a.kind < b.kind;
    return a.event < b.event;
}

}  // namespace

float ClipView::clamp_time(float t, bool wrap) const
{
    if (!finitef(t) || duration <= 0.0f) return 0.0f;
    if (wrap) {
        t -= __builtin_floorf(t / duration) * duration;
        return t >= 0.0f && t < duration ? t : 0.0f;
    }
    return clampf(t, 0.0f, duration);
}

void ClipView::sample(float t, bool wrap, ages_transform* out_local, float* out_curves) const
{
    if (frame_count == 0) return;
    t = clamp_time(t, wrap);
    uint32_t i0, i1;
    float alpha;
    frames_at(*this, t, &i0, &i1, &alpha);
    if (out_local) {
        if (acl_tracks) {
            acl_sample(acl_tracks, t, out_local, track_count);
        } else {
            const ages_transform* a = raw_frames + uint64_t(i0) * track_count;
            const ages_transform* b = raw_frames + uint64_t(i1) * track_count;
            if (alpha == 0.0f) memcpy(out_local, a, size_t(track_count) * sizeof *out_local);
            else
                for (uint32_t i = 0; i < track_count; ++i) out_local[i] = lerp_frames(a[i], b[i], alpha);
        }
    }
    if (out_curves) {
        const float* a = raw_curves + uint64_t(i0) * curve_count;
        const float* b = raw_curves + uint64_t(i1) * curve_count;
        for (uint32_t i = 0; i < curve_count; ++i) out_curves[i] = lerpf(a[i], b[i], alpha);
    }
}

Transform ClipView::root_at(float t) const
{
    if (!root_track || frame_count == 0) return Transform();
    uint32_t i0, i1;
    float alpha;
    frames_at(*this, clamp_time(t, false), &i0, &i1, &alpha);
    return transform_blend(Transform::from(root_track[i0]), Transform::from(root_track[i1]), alpha);
}

Transform ClipView::root_motion(float t0, float t1, int32_t loops) const
{
    if (!root_track) return Transform();
    const Transform total = root_at(duration);
    const Transform step = loops < 0 ? total.inverse() : total;
    uint32_t n = loops < 0 ? uint32_t(-int64_t(loops)) : uint32_t(loops);
    if (n > 1024) n = 1024;
    Transform end = root_at(t1);
    for (uint32_t i = 0; i < n; ++i) end = end * step;  // each loop starts where the last ended
    return end.relative_to(root_at(t0));
}

uint32_t ClipView::events_between(float t0, float t1, int32_t loops, bool include_t0, ClipEventHit* out,
                                  uint32_t capacity) const
{
    const Edge* list = static_cast<const Edge*>(edges);
    if (!list || edge_count == 0) return 0;
    const bool forward = loops > 0 || (loops == 0 && t1 >= t0);
    uint32_t wraps = loops < 0 ? uint32_t(-int64_t(loops)) : uint32_t(loops);
    if (wraps > kMaxLoops) wraps = kMaxLoops;
    uint32_t total = 0;
    for (uint32_t seg = 0; seg <= wraps; ++seg) {
        // The segment runs from `from` to `to` in the direction of travel.
        const float from = seg == 0 ? t0 : (forward ? 0.0f : duration);
        const float to = seg == wraps ? t1 : (forward ? duration : 0.0f);
        const bool include_from = seg == 0 ? include_t0 : true;
        for (uint32_t k = 0; k < edge_count; ++k) {
            const Edge& e = list[forward ? k : edge_count - 1 - k];
            const bool crossed = forward ? (e.time > from || (include_from && e.time == from)) && e.time <= to
                                         : (e.time < from || (include_from && e.time == from)) && e.time >= to;
            if (!crossed) continue;
            if (out && total < capacity) {
                int32_t phase = AGES_ANIM_EVENT_INSTANT;
                if (e.kind != kEdgeInstant)
                    phase = (e.kind == kEdgeBegin) == forward ? AGES_ANIM_EVENT_BEGIN : AGES_ANIM_EVENT_END;
                out[total] = ClipEventHit{e.event, phase, e.time};
            }
            ++total;
        }
    }
    return total;
}

ages_result clip_open(const void* blob, uint64_t size, ClipView* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    *out = ClipView();
    const ages_result checked = asset_check(blob, size, AGES_ASSET_CLIP, kClipBlobVersion);
    if (checked < 0) return checked;
    const ClipHeader* h = asset_array<ClipHeader>(blob, size, sizeof(ages_asset_header), 1);
    if (!h || h->frame_count == 0 || h->frame_count > kMaxFrames || h->track_count == 0 ||
        h->track_count > AGES_ANIM_MAX_BONES || h->curve_count > AGES_ANIM_MAX_CURVES ||
        h->event_count > kMaxEvents || h->sync_count > h->event_count || h->edge_count > h->event_count * 2 ||
        !finitef(h->sample_rate) || h->sample_rate <= 0.0f || !finitef(h->duration) ||
        h->duration != float(h->frame_count - 1) / h->sample_rate || !finitef(h->measured_max_error) ||
        (h->flags & ~kClipFlags) != 0 || h->root_mode < AGES_ROOT_MOTION_NONE || h->root_mode > AGES_ROOT_MOTION_KEEP ||
        (h->root_mode != AGES_ROOT_MOTION_NONE && (h->root_bone < 0 || uint32_t(h->root_bone) >= h->track_count)))
        return AGES_ERR_CORRUPT_DATA;

    ClipView v;
    v.content_hash = static_cast<const ages_asset_header*>(blob)->content_hash;
    v.skeleton_hash = h->skeleton_hash;
    v.duration = h->duration;
    v.sample_rate = h->sample_rate;
    v.frame_count = h->frame_count;
    v.track_count = h->track_count;
    v.curve_count = h->curve_count;
    v.event_count = h->event_count;
    v.sync_count = h->sync_count;
    v.flags = h->flags;
    v.root_motion_mode = h->root_mode;
    v.root_motion_bone = h->root_bone;
    v.compression = h->compression;
    v.measured_max_error = h->measured_max_error;
    v.compressed_bytes = h->compressed_bytes;
    const uint64_t curve_values = uint64_t(h->frame_count) * h->curve_count;
    v.raw_curves = asset_array<float>(blob, size, h->curves, curve_values);
    v.curve_name_ids = asset_array<uint32_t>(blob, size, h->curve_names, h->curve_count);
    v.events = asset_array<ages_clip_event>(blob, size, h->events, h->event_count);
    v.sync_markers = asset_array<ClipSyncMarker>(blob, size, h->sync, h->sync_count);
    const Edge* edges = asset_array<Edge>(blob, size, h->edges, h->edge_count);
    v.edges = edges;
    v.edge_count = h->edge_count;
    if (!v.raw_curves || !v.curve_name_ids || !v.events || !v.sync_markers || !edges) return AGES_ERR_CORRUPT_DATA;
    for (uint64_t i = 0; i < curve_values; ++i)
        if (!finitef(v.raw_curves[i])) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h->event_count; ++i)
        if (!valid_event(v.events[i], v.duration) || (i && v.events[i].start_time < v.events[i - 1].start_time))
            return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h->sync_count; ++i) {
        const ClipSyncMarker& m = v.sync_markers[i];
        if (!(m.time >= 0.0f && m.time <= v.duration) || (i && m.time < v.sync_markers[i - 1].time))
            return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < h->edge_count; ++i) {
        if (!(edges[i].time >= 0.0f && edges[i].time <= v.duration) || edges[i].event >= h->event_count ||
            edges[i].kind < kEdgeEnd || edges[i].kind > kEdgeBegin || (i && edges[i].time < edges[i - 1].time))
            return AGES_ERR_CORRUPT_DATA;
    }
    if (h->root_mode != AGES_ROOT_MOTION_NONE) {
        v.root_track = asset_array<ages_transform>(blob, size, h->root, h->frame_count);
        if (!v.root_track) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t i = 0; i < h->frame_count; ++i)
            if (!valid_transform(v.root_track[i])) return AGES_ERR_CORRUPT_DATA;
    }
    if (h->compression == AGES_CLIP_COMPRESS_RAW) {
        const uint64_t count = uint64_t(h->frame_count) * h->track_count;
        v.raw_frames = asset_array<ages_transform>(blob, size, h->tracks, count);
        if (!v.raw_frames || h->tracks_size != count * sizeof(ages_transform)) return AGES_ERR_CORRUPT_DATA;
        for (uint64_t i = 0; i < count; ++i)
            if (!valid_transform(v.raw_frames[i])) return AGES_ERR_CORRUPT_DATA;
    } else if (h->compression == AGES_CLIP_COMPRESS_ACL || h->compression == AGES_CLIP_COMPRESS_ACL_SAFE) {
        if (h->tracks % kAssetAlign != 0 || h->tracks > size ||
            !acl_validate(static_cast<const uint8_t*>(blob) + h->tracks, h->tracks_size, size - h->tracks,
                          h->track_count, h->frame_count, h->sample_rate))
            return AGES_ERR_CORRUPT_DATA;
        v.acl_tracks = static_cast<const uint8_t*>(blob) + h->tracks;
    } else {
        return AGES_ERR_CORRUPT_DATA;
    }
    *out = v;
    return AGES_OK;
}

ages_result clip_encode(Host host, const SkeletonView& skeleton, const ages_clip_desc& caller, const ages_writer* out)
{
    // The struct as of anim API 1.0, before curve_name_ids.
    constexpr size_t kSize10 = offsetof(ages_clip_desc, curve_name_ids);
    if (caller.size < kSize10 || !out || !out->write) return AGES_ERR_INVALID_ARG;
    if (caller.version != AGES_CLIP_DESC_VERSION) return AGES_ERR_VERSION;
    // Read no more than the caller's struct holds; fields past it stay zero.
    ages_clip_desc desc = {};
    memcpy(&desc, &caller, caller.size >= sizeof desc ? sizeof desc : kSize10);
    const uint32_t n = desc.track_count, frames = desc.frame_count;
    if (n != skeleton.bone_count || frames == 0 || frames > kMaxFrames || !desc.frames ||
        !finitef(desc.sample_rate) || desc.sample_rate <= 0.0f || (desc.flags & ~kClipFlags) != 0 ||
        desc.curve_count > AGES_ANIM_MAX_CURVES ||
        (desc.curve_count && (!desc.curve_values || !desc.curve_names == !desc.curve_name_ids)) ||
        desc.event_count > kMaxEvents || (desc.event_count && !desc.events) ||
        desc.compression < AGES_CLIP_COMPRESS_RAW || desc.compression > AGES_CLIP_COMPRESS_ACL_SAFE ||
        desc.root_motion_mode < AGES_ROOT_MOTION_NONE || desc.root_motion_mode > AGES_ROOT_MOTION_KEEP ||
        uint64_t(frames) * n * sizeof(ages_transform) > kMaxAssetSize / 2 ||
        uint64_t(frames) * desc.curve_count * sizeof(float) > kMaxAssetSize / 4)
        return AGES_ERR_INVALID_ARG;
    const bool root = desc.root_motion_mode != AGES_ROOT_MOTION_NONE && desc.root_motion_bone != AGES_ANIM_NO_BONE;
    if (root && (desc.root_motion_bone < 0 || uint32_t(desc.root_motion_bone) >= n ||
                 skeleton.parents[desc.root_motion_bone] >= 0))
        return AGES_ERR_INVALID_ARG;  // root motion comes from a root bone
    const float duration = float(frames - 1) / desc.sample_rate;
    if (!finitef(duration)) return AGES_ERR_INVALID_ARG;
    const Space space(host.space());

    // Copy the frames with zeroed padding and unit rotations.
    const uint32_t total = frames * n;
    Array<ages_transform> pose(host, AGES_MEM_TEMP);
    if (!pose.resize(total)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < total; ++i) {
        if (!finite_transform(desc.frames[i])) return AGES_ERR_INVALID_ARG;
        const float length_sq = quat_dot(desc.frames[i].rot, desc.frames[i].rot);
        if (!(length_sq > 0.5f && length_sq < 1.5f)) return AGES_ERR_INVALID_ARG;
        pose[i] = Transform::from(desc.frames[i]).to_ages();
        pose[i].rot = quat_normalize(pose[i].rot);
    }

    Array<ages_transform> root_track(host, AGES_MEM_TEMP);
    if (root) {
        if (!root_track.resize(frames)) return AGES_ERR_OUT_OF_MEMORY;
        const uint32_t bone = uint32_t(desc.root_motion_bone);
        const Transform first = Transform::from(pose[bone]);
        // The pose keeps frame 0 without its offset along the ground.
        const Transform locked(first.q, space.up() * space.vertical(first.t), first.s);
        for (uint32_t f = 0; f < frames; ++f) {
            Transform delta = Transform::from(pose[f * n + bone]).relative_to(first);
            delta.s = ages_vec3{1.0f, 1.0f, 1.0f};
            root_track[f] = delta.to_ages();
            if (desc.root_motion_mode == AGES_ROOT_MOTION_EXTRACT) pose[f * n + bone] = locked.to_ages();
        }
    }

    // Events sorted by start (stable), their begin/end points and sync markers.
    Array<ages_clip_event> events(host, AGES_MEM_TEMP);
    Array<Edge> edges(host, AGES_MEM_TEMP);
    Array<ClipSyncMarker> sync(host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < desc.event_count; ++i) {
        ages_clip_event e = desc.events[i];
        // Allow rounding at the very end of the clip.
        if (e.end_time > duration && e.end_time <= duration + 1e-3f) e.end_time = duration;
        if (e.start_time > duration && e.start_time <= duration + 1e-3f) e.start_time = duration;
        if (!valid_event(e, duration)) return AGES_ERR_INVALID_ARG;
        uint32_t at = events.size();
        while (at > 0 && events[at - 1].start_time > e.start_time) --at;
        if (!events.insert(at, e)) return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t i = 0; i < events.size(); ++i) {
        const ages_clip_event& e = events[i];
        const bool window = e.end_time > e.start_time;
        const Edge points[2] = {{e.start_time, i, window ? kEdgeBegin : kEdgeInstant}, {e.end_time, i, kEdgeEnd}};
        for (uint32_t k = 0; k < (window ? 2u : 1u); ++k) {
            uint32_t at = edges.size();
            while (at > 0 && edge_before(points[k], edges[at - 1])) --at;
            if (!edges.insert(at, points[k])) return AGES_ERR_OUT_OF_MEMORY;
        }
        if (e.kind == AGES_CLIP_EVENT_SYNC && !sync.push(ClipSyncMarker{e.start_time, e.name_id}))
            return AGES_ERR_OUT_OF_MEMORY;
    }

    Array<uint32_t> curve_ids(host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < desc.curve_count; ++i) {
        uint32_t id = 0;
        if (desc.curve_names) {
            const char* name = desc.curve_names[i];
            if (!name || !*name) return AGES_ERR_INVALID_ARG;
            id = ages_name_id(name);
        } else {
            id = desc.curve_name_ids[i];
        }
        for (uint32_t j = 0; j < i; ++j)
            if (curve_ids[j] == id) return AGES_ERR_INVALID_ARG;
        if (!curve_ids.push(id)) return AGES_ERR_OUT_OF_MEMORY;
    }
    const uint32_t curve_values = frames * desc.curve_count;
    for (uint32_t i = 0; i < curve_values; ++i)
        if (!finitef(desc.curve_values[i])) return AGES_ERR_INVALID_ARG;

    Array<uint8_t> acl(host, AGES_MEM_TEMP);
    float measured = 0.0f;
    if (desc.compression != AGES_CLIP_COMPRESS_RAW) {
        const float max_error = desc.max_error > 0.0f ? desc.max_error : space.cm(0.01f);
        const float shell = desc.shell_distance > 0.0f ? desc.shell_distance : space.cm(3.0f);
        const ages_result r = acl_compress(host, skeleton.parents, pose.data(), n, frames, desc.sample_rate,
                                           max_error, shell, desc.compression == AGES_CLIP_COMPRESS_ACL_SAFE, &acl,
                                           &measured);
        if (r < 0) return r;
    }

    AssetBuilder b(host);
    const uint32_t header_at = b.append(nullptr, sizeof(ClipHeader));
    ClipHeader h = {};
    h.skeleton_hash = skeleton.content_hash;
    h.duration = duration;
    h.sample_rate = desc.sample_rate;
    h.measured_max_error = measured;
    h.flags = desc.flags;
    h.frame_count = frames;
    h.track_count = n;
    h.curve_count = desc.curve_count;
    h.event_count = events.size();
    h.sync_count = sync.size();
    h.edge_count = edges.size();
    h.root_mode = root ? desc.root_motion_mode : AGES_ROOT_MOTION_NONE;
    h.root_bone = root ? desc.root_motion_bone : AGES_ANIM_NO_BONE;
    h.compression = desc.compression;
    h.curves = b.append_array(desc.curve_values, curve_values);
    h.curve_names = b.append_array(curve_ids.data(), curve_ids.size());
    h.events = b.append_array(events.data(), events.size());
    h.sync = b.append_array(sync.data(), sync.size());
    h.edges = b.append_array(edges.data(), edges.size());
    if (root) h.root = b.append_array(root_track.data(), frames);
    // Pose data last, so ACL's read-ahead stays inside the blob.
    if (desc.compression == AGES_CLIP_COMPRESS_RAW) {
        h.tracks = b.append_array(pose.data(), total);
        h.tracks_size = uint32_t(uint64_t(total) * sizeof(ages_transform));
        h.compressed_bytes = h.tracks_size;
    } else {
        h.tracks = b.append_array(acl.data(), acl.size());
        h.tracks_size = acl.size();
        h.compressed_bytes = acl.size();
        b.append(nullptr, kAclTailPadding);
    }
    h.compressed_bytes += uint64_t(curve_values) * sizeof(float);
    if (b.ok()) memcpy(b.at(header_at), &h, sizeof h);
    return b.finish(AGES_ASSET_CLIP, kClipBlobVersion, out);
}

}  // namespace anim
}  // namespace ages
