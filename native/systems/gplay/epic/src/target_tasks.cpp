// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/GameplayTargetingSystem/Source/GameplayTargetingSystem/Private/Tasks/
//           TargetingSelectionTask_{AOE,Trace,SourceActor}.cpp, TargetingFilterTask_{ActorClass,
//           BasicFilterTemplate,SortByDistance}.cpp, TargetingSortTask_Base.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

// The eight targeting tasks. Collision queries are jobs the host answers.
#include <string.h>

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_gplay_defs.h"
#include "src/target_internal.hpp"

namespace ages {
namespace gplay {
namespace target {
namespace {

constexpr uint32_t kExpandedTags = 64;

const ages_gplay_target_header& header(const Asset& a)
{
    return *reinterpret_cast<const ages_gplay_target_header*>(a.data());
}

const ages_gplay_target_task_def* task_defs(const Asset& a)
{
    return reinterpret_cast<const ages_gplay_target_task_def*>(a.data() + sizeof(ages_gplay_target_header));
}

const uint32_t* tag_ids(const Asset& a)
{
    return reinterpret_cast<const uint32_t*>(task_defs(a) + header(a).task_count);
}

struct Basis {
    ages_vec3 forward, right, up;
};

Basis space_basis(const ages_space& s)
{
    return Basis{s.forward, s.right, s.up};
}

Basis rotate(const Basis& b, ages_quat q)
{
    return Basis{dmath::quat_rotate(q, b.forward), dmath::quat_rotate(q, b.right), dmath::quat_rotate(q, b.up)};
}

ages_vec3 combine(const Basis& b, const float v[3])  // v is (forward, right, up)
{
    return dmath::add(dmath::add(dmath::scale(b.forward, v[0]), dmath::scale(b.right, v[1])), dmath::scale(b.up, v[2]));
}

// Turns a basis by yaw, then pitch, then roll about its own axes. Working on the
// axis vectors keeps this the same in either handedness.
Basis turn(Basis b, const float yaw_pitch_roll[3])
{
    float s, c;
    dmath::sincos(yaw_pitch_roll[0], &s, &c);
    Basis n = b;
    n.forward = dmath::add(dmath::scale(b.forward, c), dmath::scale(b.right, s));
    n.right = dmath::sub(dmath::scale(b.right, c), dmath::scale(b.forward, s));
    b = n;
    dmath::sincos(yaw_pitch_roll[1], &s, &c);
    n.forward = dmath::add(dmath::scale(b.forward, c), dmath::scale(b.up, s));
    n.up = dmath::sub(dmath::scale(b.up, c), dmath::scale(b.forward, s));
    b = n;
    dmath::sincos(yaw_pitch_roll[2], &s, &c);
    n.right = dmath::sub(dmath::scale(b.right, c), dmath::scale(b.up, s));
    n.up = dmath::add(dmath::scale(b.up, c), dmath::scale(b.right, s));
    return n;
}

// The host-space rotation that takes the space's own axes onto `to`.
ages_quat rotation_between(const Basis& from, const Basis& to)
{
    // m = to * transpose(from), row by column.
    const float f[3] = {from.forward.x, from.forward.y, from.forward.z};
    const float r[3] = {from.right.x, from.right.y, from.right.z};
    const float u[3] = {from.up.x, from.up.y, from.up.z};
    const float tf[3] = {to.forward.x, to.forward.y, to.forward.z};
    const float tr[3] = {to.right.x, to.right.y, to.right.z};
    const float tu[3] = {to.up.x, to.up.y, to.up.z};
    float m[3][3];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) m[i][j] = tf[i] * f[j] + tr[i] * r[j] + tu[i] * u[j];
    ages_quat q;
    const float trace = m[0][0] + m[1][1] + m[2][2];
    if (trace > 0.0f) {
        const float s = dmath::sqrt(trace + 1.0f) * 2.0f;
        q = ages_quat{(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, 0.25f * s};
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const float s = dmath::sqrt(1.0f + m[0][0] - m[1][1] - m[2][2]) * 2.0f;
        q = ages_quat{0.25f * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s};
    } else if (m[1][1] > m[2][2]) {
        const float s = dmath::sqrt(1.0f + m[1][1] - m[0][0] - m[2][2]) * 2.0f;
        q = ages_quat{(m[0][1] + m[1][0]) / s, 0.25f * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s};
    } else {
        const float s = dmath::sqrt(1.0f + m[2][2] - m[0][0] - m[1][1]) * 2.0f;
        q = ages_quat{(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25f * s, (m[1][0] - m[0][1]) / s};
    }
    return dmath::quat_normalize(q);
}

// A frame whose forward is `direction`, upright where it can be.
Basis frame_along(const Basis& space, ages_vec3 direction)
{
    Basis b;
    b.forward = dmath::normalize(direction, space.forward);
    ages_vec3 up = dmath::sub(space.up, dmath::scale(b.forward, dmath::dot(space.up, b.forward)));
    if (dmath::length_sq(up) < 1e-8f)  // straight up or down
        up = dmath::sub(space.forward, dmath::scale(b.forward, dmath::dot(space.forward, b.forward)));
    b.up = dmath::normalize(up, space.up);
    // The side of `right` follows the space's handedness.
    const float side = dmath::dot(space.right, dmath::cross(space.up, space.forward)) < 0.0f ? -1.0f : 1.0f;
    b.right = dmath::scale(dmath::cross(b.up, b.forward), side);
    return b;
}

ages_vec3 source_position(const Request& r)
{
    return r.source ? r.source_transform.pos : r.source_location;
}

ages_vec3 offset_position(const ages_space& space, const Request& r, const ages_gplay_target_task_def& d)
{
    Basis b = space_basis(space);
    if ((d.flags & AGES_GPLAY_TASKF_RELATIVE_OFFSET) && r.source) b = rotate(b, r.source_transform.rot);
    return dmath::add(source_position(r), combine(b, d.offset));
}

bool ignored(const Request& r, const ages_gplay_target_task_def& d, uint64_t entity)
{
    if (!entity) return true;
    if ((d.flags & AGES_GPLAY_TASKF_IGNORE_SOURCE) && entity == r.source) return true;
    if ((d.flags & AGES_GPLAY_TASKF_IGNORE_INSTIGATOR) && entity == r.instigator) return true;
    for (uint32_t i = 0; i < r.ignored_count; ++i)
        if (r.ignored[i] == entity) return true;
    return false;
}

// Selection appends; one entry per entity.
void append(ages_plugin_ctx& ctx, Request& r, const ages_gplay_target_hit& hit)
{
    for (uint32_t i = 0; i < r.target_count; ++i)
        if (r.hits[i].entity == hit.entity) return;
    if (r.target_count >= AGES_GPLAY_MAX_TARGETS) {
        if (!r.overflowed) ctx.host.logf(AGES_LOG_WARN, "gplay", "a request found more than %u targets", AGES_GPLAY_MAX_TARGETS);
        r.overflowed = 1;
        return;
    }
    ages_gplay_target_hit& out = r.hits[r.target_count++];
    out = hit;
    out.score = 0.0f;
}

// ShouldFilterTarget of the class filter, with tags in place of classes.
bool class_filtered(ages_plugin_ctx& ctx, const Asset& a, const ages_gplay_target_task_def& d,
                    const ages_gplay_target_hit& hit)
{
    // Sort and dedupe the hit's explicit tags, then add their parents.
    uint32_t sorted[7];
    uint32_t n = 0;
    const uint32_t count = hit.tags.count < 7 ? hit.tags.count : 7;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t id = hit.tags.ids[i];
        uint32_t at = 0;
        while (at < n && sorted[at] < id) ++at;
        if (at < n && sorted[at] == id) continue;
        for (uint32_t k = n; k > at; --k) sorted[k] = sorted[k - 1];
        sorted[at] = id;
        ++n;
    }
    uint32_t expanded_ids[kExpandedTags];
    const uint32_t needed = ctx.dictionary.expand(tags::Span{sorted, n}, expanded_ids, kExpandedTags);
    const tags::Span expanded = {expanded_ids, needed < kExpandedTags ? needed : kExpandedTags};

    const uint32_t* ids = tag_ids(a);
    for (uint32_t i = 0; i < d.ignored_count; ++i)
        if (tags::contains(expanded, ids[d.ignored_begin + i])) return true;
    for (uint32_t i = 0; i < d.required_count; ++i)
        if (tags::contains(expanded, ids[d.required_begin + i])) return false;
    return d.required_count > 0;
}

// Reverse iteration with remove-at-swap, which fixes the output order.
template <class Filtered>
void filter(Request& r, Filtered filtered)
{
    for (uint32_t i = r.target_count; i > 0; --i)
        if (filtered(i - 1)) r.hits[i - 1] = r.hits[--r.target_count];
}

// UTargetingSortTask_Base::Execute with a stable sort.
void score_and_sort(Request& r, const ages_gplay_target_task_def& d, const float* raw)
{
    float highest = 0.0f;
    for (uint32_t i = 0; i < r.target_count; ++i)
        if (raw[i] > highest) highest = raw[i];
    const float multiplier = (d.flags & AGES_GPLAY_TASKF_ASCENDING) ? 1.0f : -1.0f;
    for (uint32_t i = 0; i < r.target_count; ++i)
        r.hits[i].score += (highest != 0.0f ? raw[i] / highest : 0.0f) * multiplier;
    for (uint32_t i = 1; i < r.target_count; ++i) {
        const ages_gplay_target_hit moved = r.hits[i];
        uint32_t k = i;
        for (; k > 0 && moved.score < r.hits[k - 1].score; --k) r.hits[k] = r.hits[k - 1];
        r.hits[k] = moved;
    }
}

void area_job(const ages_space& space, const Request& r, const ages_gplay_target_task_def& d, ages_gplay_target_job* job)
{
    const Basis own = space_basis(space);
    const Basis turned = turn(r.source ? rotate(own, r.source_transform.rot) : own, d.rotation);
    job->kind = AGES_GPLAY_JOB_OVERLAP;
    job->start = offset_position(space, r, d);
    job->end = job->start;
    job->rot = rotation_between(own, turned);
    job->axis = turned.up;
    // Box half extents are authored (forward, right, up); the job's follow the
    // host's own axes.
    const float he[3] = {d.half_extents[0], d.shape == AGES_GPLAY_AOE_CYLINDER ? d.half_extents[0] : d.half_extents[1],
                         d.half_extents[2]};
    const ages_vec3 f = own.forward, rt = own.right, u = own.up;
    job->half_extents = ages_vec3{__builtin_fabsf(f.x) * he[0] + __builtin_fabsf(rt.x) * he[1] + __builtin_fabsf(u.x) * he[2],
                                  __builtin_fabsf(f.y) * he[0] + __builtin_fabsf(rt.y) * he[1] + __builtin_fabsf(u.y) * he[2],
                                  __builtin_fabsf(f.z) * he[0] + __builtin_fabsf(rt.z) * he[1] + __builtin_fabsf(u.z) * he[2]};
    job->radius = d.radius;
    job->half_height = d.half_height;
    switch (d.shape) {
    case AGES_GPLAY_AOE_BOX:
    case AGES_GPLAY_AOE_CYLINDER: job->geom = AGES_GPLAY_GEOM_BOX; break;
    case AGES_GPLAY_AOE_SPHERE: job->geom = AGES_GPLAY_GEOM_SPHERE; break;
    case AGES_GPLAY_AOE_CAPSULE: job->geom = AGES_GPLAY_GEOM_CAPSULE; break;
    default:
        job->geom = AGES_GPLAY_GEOM_SOURCE;
        job->host_kind = d.host_kind;
        break;
    }
    job->flags = AGES_GPLAY_JOB_MULTI;
}

void trace_job(const ages_space& space, const Request& r, const ages_gplay_target_task_def& d, ages_gplay_target_job* job)
{
    const Basis own = space_basis(space);
    const bool has_direction = d.direction[0] != 0.0f || d.direction[1] != 0.0f || d.direction[2] != 0.0f;
    const ages_vec3 direction = dmath::normalize(
        has_direction ? combine(own, d.direction) : dmath::quat_rotate(r.aim, own.forward), own.forward);
    job->kind = d.shape == AGES_GPLAY_TRACE_LINE ? AGES_GPLAY_JOB_RAYCAST : AGES_GPLAY_JOB_SWEEP;
    job->start = offset_position(space, r, d);
    job->end = dmath::add(job->start, dmath::scale(direction, d.length));
    job->rot = dmath::quat_identity();
    job->axis = own.up;
    if (d.shape == AGES_GPLAY_TRACE_BOX || d.shape == AGES_GPLAY_TRACE_CAPSULE) {
        const Basis turned = turn(frame_along(own, direction), d.rotation);
        job->rot = rotation_between(own, turned);
        job->axis = turned.up;
    }
    const float* he = d.half_extents;
    const ages_vec3 f = own.forward, rt = own.right, u = own.up;
    job->half_extents = ages_vec3{__builtin_fabsf(f.x) * he[0] + __builtin_fabsf(rt.x) * he[1] + __builtin_fabsf(u.x) * he[2],
                                  __builtin_fabsf(f.y) * he[0] + __builtin_fabsf(rt.y) * he[1] + __builtin_fabsf(u.y) * he[2],
                                  __builtin_fabsf(f.z) * he[0] + __builtin_fabsf(rt.z) * he[1] + __builtin_fabsf(u.z) * he[2]};
    job->radius = d.radius;
    job->half_height = d.half_height;
    job->geom = d.shape == AGES_GPLAY_TRACE_LINE ? AGES_GPLAY_GEOM_LINE
        : d.shape == AGES_GPLAY_TRACE_SPHERE ? AGES_GPLAY_GEOM_SPHERE
        : d.shape == AGES_GPLAY_TRACE_CAPSULE ? AGES_GPLAY_GEOM_CAPSULE : AGES_GPLAY_GEOM_BOX;
    job->flags = (d.flags & AGES_GPLAY_TASKF_MULTI) ? AGES_GPLAY_JOB_MULTI : 0u;
}

bool finite3(const float v[3])
{
    return __builtin_isfinite(v[0]) && __builtin_isfinite(v[1]) && __builtin_isfinite(v[2]);
}

}  // namespace

ages_result check_asset(const uint8_t* blob, uint64_t size)
{
    if (size < sizeof(ages_gplay_target_header)) return AGES_ERR_CORRUPT_DATA;
    ages_gplay_target_header h;
    memcpy(&h, blob, sizeof(h));
    if (h.magic != AGES_GPLAY_TARGET_MAGIC || h.version != AGES_GPLAY_ASSET_VERSION || h.total_size != size
        || h.flags != 0 || h.task_count < 1 || h.task_count > AGES_GPLAY_MAX_TARGET_TASKS || h.tag_count > (1u << 16)
        || size != sizeof(h) + uint64_t(h.task_count) * sizeof(ages_gplay_target_task_def) + uint64_t(h.tag_count) * 4u)
        return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h.task_count; ++i) {
        ages_gplay_target_task_def d;
        memcpy(&d, blob + sizeof(h) + uint64_t(i) * sizeof(d), sizeof(d));
        if (d.type < AGES_GPLAY_TASK_SELECT_AOE || d.type > AGES_GPLAY_TASK_SORT_HOST || d.flags > 127u
            || uint64_t(d.required_begin) + d.required_count > h.tag_count
            || uint64_t(d.ignored_begin) + d.ignored_count > h.tag_count)
            return AGES_ERR_CORRUPT_DATA;
        if (d.type == AGES_GPLAY_TASK_SELECT_AOE && d.shape > AGES_GPLAY_AOE_SOURCE_COMPONENT)
            return AGES_ERR_CORRUPT_DATA;
        if (d.type == AGES_GPLAY_TASK_SELECT_TRACE && d.shape > AGES_GPLAY_TRACE_BOX) return AGES_ERR_CORRUPT_DATA;
        if (!finite3(d.offset) || !finite3(d.rotation) || !finite3(d.half_extents) || !finite3(d.direction)
            || !__builtin_isfinite(d.radius) || !__builtin_isfinite(d.half_height) || !__builtin_isfinite(d.length)
            || d.radius < 0.0f || d.half_height < 0.0f || d.length < 0.0f)
            return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

uint32_t task_count(const Asset& preset)
{
    return header(preset).task_count;
}

bool run_task(ages_plugin_ctx& ctx, Request& r, ages_gplay_target_job* job)
{
    const ages_gplay_target_task_def& d = task_defs(*r.asset)[r.task_index];
    const ages_space& space = ctx.host.space();
    job->task_index = r.task_index;
    job->filter_id = d.filter_id;
    job->target_count = r.target_count;
    if (d.flags & AGES_GPLAY_TASKF_COMPLEX) job->flags = AGES_GPLAY_JOB_COMPLEX;
    const uint32_t complex = job->flags;

    switch (d.type) {
    case AGES_GPLAY_TASK_SELECT_AOE:
        area_job(space, r, d, job);
        job->flags |= complex;
        return true;
    case AGES_GPLAY_TASK_SELECT_TRACE:
        trace_job(space, r, d, job);
        job->flags |= complex;
        return true;
    case AGES_GPLAY_TASK_SELECT_SOURCE:
        if (r.source) {
            ages_gplay_target_hit hit = {};
            hit.entity = r.source;
            hit.point = hit.entity_location = r.source_transform.pos;
            append(ctx, r, hit);
        }
        return false;
    case AGES_GPLAY_TASK_SELECT_HOST:
        job->kind = AGES_GPLAY_JOB_HOST_SELECT;
        job->host_kind = d.host_kind;
        job->start = job->end = source_position(r);
        job->rot = r.aim;
        return true;
    case AGES_GPLAY_TASK_FILTER_CLASS:
        filter(r, [&](uint32_t i) { return class_filtered(ctx, *r.asset, d, r.hits[i]); });
        return false;
    case AGES_GPLAY_TASK_FILTER_HOST:
    case AGES_GPLAY_TASK_SORT_HOST:
        if (!r.target_count) return false;
        job->kind = d.type == AGES_GPLAY_TASK_FILTER_HOST ? AGES_GPLAY_JOB_HOST_FILTER : AGES_GPLAY_JOB_HOST_SCORE;
        job->host_kind = d.host_kind;
        job->start = job->end = source_position(r);
        job->rot = r.aim;
        return true;
    default: {  // AGES_GPLAY_TASK_SORT_DISTANCE
        if (!r.target_count) return false;
        const ages_vec3 from = source_position(r);
        if (d.flags & AGES_GPLAY_TASKF_DISTANCE_TO_COLLIDER) {
            job->kind = AGES_GPLAY_JOB_DISTANCE;
            job->start = job->end = from;
            return true;
        }
        float raw[AGES_GPLAY_MAX_TARGETS];
        for (uint32_t i = 0; i < r.target_count; ++i) raw[i] = dmath::distance_sq(from, r.hits[i].entity_location);
        score_and_sort(r, d, raw);
        return false;
    }
    }
}

ages_result apply_reply(ages_plugin_ctx& ctx, Request& r, const ages_gplay_target_reply& reply)
{
    const ages_gplay_target_task_def& d = task_defs(*r.asset)[r.task_index];
    const ages_space& space = ctx.host.space();
    switch (d.type) {
    case AGES_GPLAY_TASK_SELECT_AOE:
    case AGES_GPLAY_TASK_SELECT_TRACE:
    case AGES_GPLAY_TASK_SELECT_HOST: {
        if (reply.count && !reply.hits) return AGES_ERR_INVALID_ARG;
        const bool area = d.type == AGES_GPLAY_TASK_SELECT_AOE;
        const ages_vec3 from = area ? offset_position(space, r, d) : source_position(r);
        const ages_vec3 up = space.up;
        for (uint32_t i = 0; i < reply.count; ++i) {
            ages_gplay_target_hit hit = reply.hits[i];
            if (ignored(r, d, hit.entity)) continue;
            if (area) {
                if (d.shape == AGES_GPLAY_AOE_CYLINDER) {  // a box overlap, cut to the radius
                    const ages_vec3 to = dmath::sub(hit.entity_location, from);
                    const ages_vec3 flat = dmath::sub(to, dmath::scale(up, dmath::dot(to, up)));
                    if (dmath::length_sq(flat) > d.half_extents[0] * d.half_extents[0]) continue;
                }
                hit.point = hit.entity_location;
                hit.distance = dmath::distance(hit.entity_location, from);
            }
            append(ctx, r, hit);
        }
        return AGES_OK;
    }
    case AGES_GPLAY_TASK_FILTER_HOST:
        if (reply.count != r.target_count || (reply.count && !reply.keep)) return AGES_ERR_INVALID_ARG;
        filter(r, [&](uint32_t i) { return reply.keep[i] == 0; });
        return AGES_OK;
    default: {  // the two sorts
        if (reply.count != r.target_count || (reply.count && !reply.values)) return AGES_ERR_INVALID_ARG;
        float raw[AGES_GPLAY_MAX_TARGETS];
        for (uint32_t i = 0; i < r.target_count; ++i) {
            const float v = reply.values[i];
            if (!__builtin_isfinite(v)) return AGES_ERR_INVALID_ARG;
            if (d.type == AGES_GPLAY_TASK_SORT_DISTANCE)
                // A negative distance means no collider: use the location.
                raw[i] = v >= 0.0f ? v * v : dmath::distance_sq(source_position(r), r.hits[i].entity_location);
            else
                raw[i] = v;
        }
        score_and_sort(r, d, raw);
        return AGES_OK;
    }
    }
}

}  // namespace target
}  // namespace gplay
}  // namespace ages
