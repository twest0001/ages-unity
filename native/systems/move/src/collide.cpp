// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Character against character (AGES_MOVE_WORLD_CHARACTER_COLLISION): the query
// shape is swept against the other characters' tick-start capsules, so the
// result does not depend on the order characters are simulated in. A box query
// is treated as the capsule inscribed in it.
#include "src/runtime.hpp"

namespace ages {
namespace move {

namespace {

using sim::Vec3;

struct Closest {
    Vec3 a, b;  // closest points of the two segments
    float distance;
};

// Segments p1..q1 and p2..q2 (Ericson, Real-Time Collision Detection 5.1.9).
Closest closest_segments(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2)
{
    const Vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const float a = d1.dot(d1), e = d2.dot(d2), f = d2.dot(r);
    float s = 0.0f, t = 0.0f;
    if (a <= sim::kSmallNumber && e <= sim::kSmallNumber) {
    } else if (a <= sim::kSmallNumber) {
        t = sim::clamp(f / e, 0.0f, 1.0f);
    } else {
        const float c = d1.dot(r);
        if (e <= sim::kSmallNumber) {
            s = sim::clamp(-c / a, 0.0f, 1.0f);
        } else {
            const float b = d1.dot(d2);
            const float denom = a * e - b * b;
            if (denom > sim::kSmallNumber) s = sim::clamp((b * f - c * e) / denom, 0.0f, 1.0f);
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = sim::clamp(-c / a, 0.0f, 1.0f);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = sim::clamp((b - c) / a, 0.0f, 1.0f);
            }
        }
    }
    Closest out;
    out.a = p1 + d1 * s;
    out.b = p2 + d2 * t;
    out.distance = (out.a - out.b).size();
    return out;
}

struct Shape {
    Vec3 axis;   // unit
    float core;  // half length of the segment
    float radius;
};

Closest between(const Shape& moving, const Vec3& at, const BodyCapsule& other)
{
    const float core = sim::max(0.0f, other.half_height - other.radius);
    const Vec3 o = other.position, axis = other.axis;
    return closest_segments(at - moving.axis * moving.core, at + moving.axis * moving.core, o - axis * core,
                            o + axis * core);
}

void insert_hit(ages_move_query_result& r, const ages_move_hit& hit)
{
    const bool penetrating = (hit.flags & AGES_MOVE_HIT_START_PENETRATING) != 0;
    uint32_t at = 0;
    while (at < r.hit_count && (r.hits[at].flags & AGES_MOVE_HIT_START_PENETRATING)) ++at;
    if (!penetrating) {
        // Only the first blocking hit that did not start inside is kept.
        if (at < r.hit_count) {
            if (r.hits[at].time > hit.time) r.hits[at] = hit;
            return;
        }
    }
    if (r.hit_count == AGES_MOVE_MAX_HITS) {
        r.flags |= AGES_MOVE_RESULT_TRUNCATED;
        if (!penetrating) return;
        if (at >= AGES_MOVE_MAX_HITS) return;
        --r.hit_count;  // the last (a blocking hit or a later overlap) makes room
    }
    for (uint32_t i = r.hit_count; i > at; --i) r.hits[i] = r.hits[i - 1];
    r.hits[at] = hit;
    ++r.hit_count;
}

}  // namespace

void merge_characters(const World& w, uint32_t self_index, const ages_move_query& q, ages_move_query_result& r,
                      const sim::Space& space)
{
    if (q.kind == AGES_MOVE_QUERY_NAV_PROJECT) return;
    const sim::Quat rotation(q.rotation);
    Shape moving;
    moving.axis = space.up_of(rotation);
    moving.radius = 0.0f;
    moving.core = 0.0f;
    if (q.kind == AGES_MOVE_QUERY_SWEEP_CAPSULE || q.kind == AGES_MOVE_QUERY_OVERLAP) {
        moving.radius = q.radius;
        moving.core = sim::max(0.0f, q.half_height - q.radius);
    } else if (q.kind == AGES_MOVE_QUERY_SWEEP_BOX) {
        // box_half is (right, up, forward) extents.
        moving.radius = sim::min(sim::min(q.box_half.x, q.box_half.z), q.box_half.y);
        moving.core = sim::max(0.0f, q.box_half.y - moving.radius);
    } else if (q.kind != AGES_MOVE_QUERY_LINE) {
        return;
    }

    const Vec3 start(q.start);
    const Vec3 delta = q.kind == AGES_MOVE_QUERY_OVERLAP ? Vec3() : Vec3(q.end) - start;
    const float length = delta.size();

    for (uint32_t i = 0; i < w.capsules.size(); ++i) {
        if (i == self_index || !w.active[i]) continue;
        const BodyCapsule& other = w.capsules[i];
        const float reach = moving.radius + other.radius;
        // Cheap rejection: bounding spheres of the whole sweep.
        const float far = length + reach + moving.core + other.half_height;
        if ((Vec3(other.position) - start).size_squared() > far * far) continue;

        Closest c = between(moving, start, other);
        float t = 0.0f;
        const bool overlapping = c.distance < reach;
        if (!overlapping) {
            if (length <= sim::kSmallNumber) continue;
            const float tolerance = 0.001f * reach;
            bool hit = false;
            // Conservative advancement: the distance cannot shrink faster than the motion.
            for (uint32_t step = 0; step < 48; ++step) {
                const float gap = c.distance - reach;
                if (gap <= tolerance) {
                    hit = (c.a - c.b).dot(delta) < 0.0f;  // still closing in
                    break;
                }
                t += gap / length;
                if (t > 1.0f) break;
                c = between(moving, start + delta * t, other);
            }
            if (!hit) continue;
        }
        if (q.kind == AGES_MOVE_QUERY_OVERLAP) {
            if (overlapping) r.flags |= AGES_MOVE_RESULT_OVERLAP_BLOCKED;
            continue;
        }
        Vec3 normal = (c.a - c.b).safe_normal();
        if (normal.is_zero()) normal = (start - Vec3(other.position)).safe_normal();
        if (normal.is_zero()) normal = space.up();

        ages_move_hit h;
        memset(&h, 0, sizeof(h));
        h.flags = AGES_MOVE_HIT_BLOCKING | AGES_MOVE_HIT_NO_STEP_UP;
        h.time = t;
        h.distance = t * length;
        h.location = start + delta * t;
        h.normal = normal;
        h.impact_point = c.b + normal * other.radius;
        h.impact_normal = normal;
        if (overlapping) {
            h.flags |= AGES_MOVE_HIT_START_PENETRATING;
            h.penetration_depth = reach - c.distance;
        }
        insert_hit(r, h);
    }
}

}  // namespace move
}  // namespace ages
