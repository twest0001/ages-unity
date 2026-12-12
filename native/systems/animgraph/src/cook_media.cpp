// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cooking blend profiles, blend spaces and montages. The 2D sample mesh is a
// Bowyer-Watson Delaunay triangulation in axis-normalized coordinates.
#include <string.h>

#include "ages/animcore/asset_blob.hpp"
#include "ages/animcore/math.hpp"
#include "media_blob.hpp"

namespace ages {
namespace animgraph {
namespace {

struct Point {
    double x, y;
};
struct Tri {
    uint32_t v[3];
    uint32_t bad;
};
struct Edge {
    uint32_t a, b;
};

constexpr uint32_t kMaxPoints = AGES_ANIMGRAPH_MAX_BLEND_SAMPLES + 3;
constexpr uint32_t kMaxTris = 2 * kMaxPoints + 8;

double cross(const Point& a, const Point& b, const Point& c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

// d strictly inside the circle through a, b, c.
bool in_circle(const Point& a, const Point& b, const Point& c, const Point& d)
{
    const double ax = a.x - d.x, ay = a.y - d.y;
    const double bx = b.x - d.x, by = b.y - d.y;
    const double cx = c.x - d.x, cy = c.y - d.y;
    const double det = (ax * ax + ay * ay) * (bx * cy - cx * by) - (bx * bx + by * by) * (ax * cy - cx * ay) +
                       (cx * cx + cy * cy) * (ax * by - bx * ay);
    return cross(a, b, c) > 0 ? det > 1e-12 : det < -1e-12;
}

// points: [count + 3], the last three are filled here. ids: sample index per point.
uint32_t triangulate(Point* points, uint32_t count, const uint32_t* ids, Tri* tris, Edge* edges,
                     SpaceElement* out)
{
    points[count] = {-30.0, -20.0};
    points[count + 1] = {30.0, -20.0};
    points[count + 2] = {0.0, 40.0};
    uint32_t n = 1;
    tris[0] = {{count, count + 1, count + 2}, 0};

    for (uint32_t p = 0; p < count; ++p) {
        uint32_t edge_count = 0;
        for (uint32_t t = 0; t < n; ++t) {
            tris[t].bad = in_circle(points[tris[t].v[0]], points[tris[t].v[1]], points[tris[t].v[2]], points[p]);
            if (!tris[t].bad) continue;
            for (uint32_t k = 0; k < 3; ++k)
                edges[edge_count++] = {tris[t].v[k], tris[t].v[(k + 1) % 3]};
        }
        uint32_t kept = 0;
        for (uint32_t t = 0; t < n; ++t)
            if (!tris[t].bad) tris[kept++] = tris[t];
        n = kept;
        for (uint32_t e = 0; e < edge_count; ++e) {
            bool shared = false;
            for (uint32_t f = 0; f < edge_count && !shared; ++f)
                shared = f != e && ((edges[f].a == edges[e].a && edges[f].b == edges[e].b) ||
                                    (edges[f].a == edges[e].b && edges[f].b == edges[e].a));
            if (!shared && n < kMaxTris) tris[n++] = {{edges[e].a, edges[e].b, p}, 0};
        }
    }

    uint32_t written = 0;
    for (uint32_t t = 0; t < n; ++t) {
        const uint32_t* v = tris[t].v;
        if (v[0] >= count || v[1] >= count || v[2] >= count) continue;
        const double area = cross(points[v[0]], points[v[1]], points[v[2]]);
        if (area > -1e-9 && area < 1e-9) continue;
        out[written++] = {{ids[v[0]], ids[v[1]], ids[v[2]]}, 0};
    }
    return written;
}

// 1D samples, collinear sets and fewer than three points: a chain of segments in
// the order of (x, y).
uint32_t chain(const Point* points, uint32_t count, const uint32_t* ids, uint32_t* order, SpaceElement* out)
{
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t j = i;
        while (j > 0 && (points[i].x < points[order[j - 1]].x ||
                         (points[i].x == points[order[j - 1]].x && points[i].y < points[order[j - 1]].y))) {
            order[j] = order[j - 1];
            --j;
        }
        order[j] = i;
    }
    if (count == 1) {
        out[0] = {{ids[0], ids[0], ids[0]}, 0};
        return 1;
    }
    for (uint32_t i = 0; i + 1 < count; ++i)
        out[i] = {{ids[order[i]], ids[order[i + 1]], ids[order[i + 1]]}, 0};
    return count - 1;
}

float snapped(float value, const ages_blend_axis& axis)
{
    const float range = axis.max_value - axis.min_value;
    float v = anim::clampf(value, axis.min_value, axis.max_value);
    if (axis.snap_divisions >= 1.0f) {
        const float step = range / axis.snap_divisions;
        v = axis.min_value + step * float(int32_t((v - axis.min_value) / step + 0.5f));
    }
    return v;
}

bool axis_ok(const ages_blend_axis& a)
{
    return anim::finitef(a.min_value) && anim::finitef(a.max_value) && a.max_value > a.min_value &&
           anim::finitef(a.smoothing_time) && a.smoothing_time >= 0.0f && anim::finitef(a.snap_divisions);
}

}  // namespace

ages_result blend_profile_cook(Host host, const anim::Registry& registry, ages_asset_id skeleton,
                               const ages_blend_profile_desc& desc, const ages_writer* out)
{
    anim::SkeletonView skel;
    if (desc.size < sizeof desc || desc.version != AGES_BLEND_PROFILE_DESC_VERSION) return AGES_ERR_VERSION;
    if (!registry.skeleton(skeleton, &skel)) return AGES_ERR_NOT_FOUND;
    if (desc.mode < AGES_BLEND_PROFILE_TIME || desc.mode > AGES_BLEND_PROFILE_WEIGHT ||
        desc.entry_count > skel.bone_count || (desc.entry_count && (!desc.bones || !desc.factors)))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < desc.entry_count; ++i)
        if (desc.bones[i] < 0 || uint32_t(desc.bones[i]) >= skel.bone_count || !anim::finitef(desc.factors[i]) ||
            !(desc.factors[i] > 0.0f))
            return AGES_ERR_INVALID_ARG;

    anim::AssetBuilder b(host);
    const uint32_t header_at = b.append(nullptr, sizeof(ProfileHeader));
    ProfileHeader h = {};
    h.skeleton_hash = skel.content_hash;
    h.mode = desc.mode;
    h.entry_count = desc.entry_count;
    h.bones_at = b.append_array(desc.bones, desc.entry_count);
    h.factors_at = b.append_array(desc.factors, desc.entry_count);
    if (b.ok()) memcpy(b.at(header_at), &h, sizeof h);
    return b.finish(AGES_ASSET_BLEND_PROFILE, AGES_ANIMGRAPH_BLOB_VERSION, out);
}

ages_result blend_space_cook(Host host, const anim::Registry& registry, ages_asset_id skeleton,
                             const ages_blend_space_desc& desc, const ages_writer* out)
{
    anim::SkeletonView skel;
    if (desc.size < sizeof desc || desc.version != AGES_BLEND_SPACE_DESC_VERSION) return AGES_ERR_VERSION;
    if (!registry.skeleton(skeleton, &skel)) return AGES_ERR_NOT_FOUND;
    const uint32_t n = desc.sample_count;
    if (desc.dimensions < 1 || desc.dimensions > 2 || n == 0 || n > AGES_ANIMGRAPH_MAX_BLEND_SAMPLES ||
        !desc.samples || !axis_ok(desc.axis_x) || (desc.dimensions == 2 && !axis_ok(desc.axis_y)) ||
        !anim::finitef(desc.weight_speed) || desc.weight_speed < 0.0f)
        return AGES_ERR_INVALID_ARG;

    ages_blend_sample samples[AGES_ANIMGRAPH_MAX_BLEND_SAMPLES];
    Point points[kMaxPoints];
    uint32_t ids[AGES_ANIMGRAPH_MAX_BLEND_SAMPLES];
    uint32_t order[AGES_ANIMGRAPH_MAX_BLEND_SAMPLES];
    uint32_t unique = 0;
    for (uint32_t i = 0; i < n; ++i) {
        ages_blend_sample s = desc.samples[i];
        anim::ClipView clip;
        if (!registry.clip(s.clip, &clip)) return AGES_ERR_NOT_FOUND;
        if (clip.skeleton_hash != skel.content_hash || !anim::finitef(s.x) || !anim::finitef(s.y) ||
            !anim::finitef(s.rate) || s.rate < 0.0f)
            return AGES_ERR_INVALID_ARG;
        if (s.rate == 0.0f) s.rate = 1.0f;
        s._pad0 = 0;
        s.x = snapped(s.x, desc.axis_x);
        s.y = desc.dimensions == 2 ? snapped(s.y, desc.axis_y) : 0.0f;
        samples[i] = s;

        Point p;
        p.x = double(s.x - desc.axis_x.min_value) / double(desc.axis_x.max_value - desc.axis_x.min_value);
        p.y = desc.dimensions == 2
                  ? double(s.y - desc.axis_y.min_value) / double(desc.axis_y.max_value - desc.axis_y.min_value)
                  : 0.0;
        bool duplicate = false;  // a later sample at the same point never gets weight
        for (uint32_t k = 0; k < unique && !duplicate; ++k)
            duplicate = anim::absf(float(points[k].x - p.x)) < 1e-5f && anim::absf(float(points[k].y - p.y)) < 1e-5f;
        if (duplicate) continue;
        points[unique] = p;
        ids[unique++] = i;
    }

    Tri* tris = host.alloc<Tri>(kMaxTris);
    Edge* edges = host.alloc<Edge>(3 * kMaxTris);
    SpaceElement* elements = host.alloc<SpaceElement>(kMaxTris);
    ages_result result = AGES_ERR_OUT_OF_MEMORY;
    if (tris && edges && elements) {
        uint32_t element_count =
            desc.dimensions == 2 && unique >= 3 ? triangulate(points, unique, ids, tris, edges, elements) : 0;
        if (element_count == 0) element_count = chain(points, unique, ids, order, elements);

        anim::AssetBuilder b(host);
        const uint32_t header_at = b.append(nullptr, sizeof(SpaceHeader));
        SpaceHeader h = {};
        h.skeleton_hash = skel.content_hash;
        h.dimensions = desc.dimensions;
        h.flags = desc.flags;
        h.axis_x = desc.axis_x;
        h.axis_y = desc.axis_y;
        h.weight_speed = desc.weight_speed;
        h.sample_count = n;
        h.element_count = element_count;
        h.samples_at = b.append_array(samples, n);
        h.elements_at = b.append_array(elements, element_count);
        if (b.ok()) memcpy(b.at(header_at), &h, sizeof h);
        result = b.finish(AGES_ASSET_BLEND_SPACE, AGES_ANIMGRAPH_BLOB_VERSION, out);
    }
    host.free(tris);
    host.free(edges);
    host.free(elements);
    return result;
}

ages_result montage_cook(Host host, const anim::Registry& registry, ages_asset_id skeleton,
                         const ages_montage_desc& desc, const ages_writer* out)
{
    anim::SkeletonView skel;
    if (desc.size < sizeof desc || desc.version != AGES_MONTAGE_DESC_VERSION) return AGES_ERR_VERSION;
    if (!registry.skeleton(skeleton, &skel)) return AGES_ERR_NOT_FOUND;
    if (desc.slot_track_count == 0 || desc.slot_track_count > AGES_ANIMGRAPH_MAX_SLOT_TRACKS ||
        desc.segment_count == 0 || desc.segment_count > 1024 || desc.section_count == 0 ||
        desc.section_count > AGES_ANIMGRAPH_MAX_SECTIONS || desc.event_count > 4096 || !desc.slot_name_ids ||
        !desc.segments || !desc.sections || (desc.event_count && !desc.events))
        return AGES_ERR_INVALID_ARG;

    float duration = 0.0f;
    for (uint32_t i = 0; i < desc.segment_count; ++i) {
        const ages_montage_segment& s = desc.segments[i];
        anim::ClipView clip;
        if (!registry.clip(s.clip, &clip)) return AGES_ERR_NOT_FOUND;
        if (clip.skeleton_hash != skel.content_hash || s.slot_track >= desc.slot_track_count ||
            s.loop_count == 0 || !anim::finitef(s.start_time) || s.start_time < 0.0f ||
            !anim::finitef(s.clip_start) || s.clip_start < 0.0f || !anim::finitef(s.clip_end) ||
            !(s.clip_end > s.clip_start) || s.clip_end > clip.duration + 0.001f || !anim::finitef(s.rate) ||
            !(s.rate > 0.0f))
            return AGES_ERR_INVALID_ARG;
        duration = anim::maxf(duration, s.start_time + (s.clip_end - s.clip_start) / s.rate * float(s.loop_count));
    }
    for (uint32_t i = 0; i < desc.section_count; ++i) {
        const ages_montage_section& s = desc.sections[i];
        const float previous = i ? desc.sections[i - 1].start_time : 0.0f;
        if (!anim::finitef(s.start_time) || (i == 0 && s.start_time != 0.0f) || s.start_time < previous ||
            !(s.start_time < duration) || s.next_section < -1 || s.next_section >= int32_t(desc.section_count))
            return AGES_ERR_INVALID_ARG;
        for (uint32_t k = 0; k < i; ++k)
            if (desc.sections[k].name_id == s.name_id) return AGES_ERR_INVALID_ARG;
    }

    ages_clip_event* events = desc.event_count ? host.alloc<ages_clip_event>(desc.event_count) : nullptr;
    if (desc.event_count && !events) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < desc.event_count; ++i) {
        uint32_t j = i;
        while (j > 0 && desc.events[i].start_time < events[j - 1].start_time) {
            events[j] = events[j - 1];
            --j;
        }
        events[j] = desc.events[i];
    }

    anim::AssetBuilder b(host);
    const uint32_t header_at = b.append(nullptr, sizeof(MontageHeader));
    MontageHeader h = {};
    h.skeleton_hash = skel.content_hash;
    h.blend_in_profile = desc.blend_in_profile;
    h.blend_out_profile = desc.blend_out_profile;
    h.flags = desc.flags;
    h.group_name_id = desc.group_name_id;
    h.sync_group = desc.sync_group;
    h.duration = duration;
    h.blend_in_time = anim::maxf(0.0f, desc.blend_in_time);
    h.blend_out_time = anim::maxf(0.0f, desc.blend_out_time);
    h.blend_out_trigger_time = desc.blend_out_trigger_time;
    h.blend_in_ease = desc.blend_in_ease;
    h.blend_out_ease = desc.blend_out_ease;
    h.slot_track_count = desc.slot_track_count;
    h.segment_count = desc.segment_count;
    h.section_count = desc.section_count;
    h.event_count = desc.event_count;
    h.slots_at = b.append_array(desc.slot_name_ids, desc.slot_track_count);
    h.segments_at = b.append_array(desc.segments, desc.segment_count);
    h.sections_at = b.append_array(desc.sections, desc.section_count);
    h.events_at = b.append_array(events, desc.event_count);
    host.free(events);
    if (b.ok()) memcpy(b.at(header_at), &h, sizeof h);
    return b.finish(AGES_ASSET_MONTAGE, AGES_ANIMGRAPH_BLOB_VERSION, out);
}

ages_result montage_query(const anim::Registry& registry, ages_asset_id montage, ages_montage_info* out)
{
    const MontageView* m = find_montage(registry, montage);
    if (!m) return AGES_ERR_NOT_FOUND;
    if (!out || out->size < sizeof *out) return AGES_ERR_INVALID_ARG;
    out->size = sizeof *out;
    out->version = AGES_MONTAGE_INFO_VERSION;
    out->duration = m->h->duration;
    out->section_count = m->h->section_count;
    out->slot_track_count = m->h->slot_track_count;
    out->group_name_id = m->h->group_name_id;
    return AGES_OK;
}

}  // namespace animgraph
}  // namespace ages
