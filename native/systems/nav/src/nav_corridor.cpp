// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Path corridor (own code): a width on each side of every path point, cut short
// by walls, and a look-ahead target that keeps the agent's lane inside it.
#include "nav_follow.hpp"

namespace ages {
namespace nav {

namespace {

ages_vec3 flat(const SpaceMap& s, ages_vec3 v)
{
    return dmath::sub(v, dmath::scale(s.up, dmath::dot(v, s.up)));
}

// Unit direction of the path at point i: the bisector of the segments around it.
ages_vec3 direction_at(const SpaceMap& s, const ages_nav_path_point* path, uint32_t count, uint32_t i)
{
    ages_vec3 d = {0.0f, 0.0f, 0.0f};
    if (i > 0) d = dmath::normalize(flat(s, dmath::sub(path[i].position, path[i - 1].position)));
    if (i + 1 < count)
        d = dmath::add(d, dmath::normalize(flat(s, dmath::sub(path[i + 1].position, path[i].position))));
    return dmath::normalize(d, s.forward);  // forward if the path doubles back
}

// The unit vector to the LEFT of `direction`, whatever the space's handedness.
ages_vec3 side_of(const SpaceMap& s, ages_vec3 direction)
{
    const ages_vec3 c = dmath::cross(s.up, direction);
    return dmath::normalize(s.reflects ? c : dmath::scale(c, -1.0f), dmath::scale(s.right, -1.0f));
}

// Distance from `origin` along unit `ray` to the segment, on the ground plane, or
// `limit` when there is no nearer hit.
float cast(const SpaceMap& s, ages_vec3 origin, ages_vec3 ray, const ages_nav_epic_edge& e, float limit)
{
    // 2D coordinates: along the ray and across it.
    const ages_vec3 across = side_of(s, ray);
    const ages_vec3 a = dmath::sub(e.start, origin);
    const ages_vec3 b = dmath::sub(e.end, origin);
    const float ay = dmath::dot(a, across), by = dmath::dot(b, across);
    if ((ay > 0.0f && by > 0.0f) || (ay < 0.0f && by < 0.0f) || ay == by) return limit;
    const float t = ay / (ay - by);
    const float x = dmath::dot(a, ray) + (dmath::dot(b, ray) - dmath::dot(a, ray)) * t;
    return x >= 0.0f && x < limit ? x : limit;
}

}  // namespace

uint32_t corridor_build(const SpaceMap& space, const ages_nav_path_point* path, uint32_t point_count,
                        const ages_nav_epic_edge* edges, uint32_t edge_count, float max_half_width,
                        ages_nav_corridor_slice* out, uint32_t capacity)
{
    const uint32_t count = point_count < capacity ? point_count : capacity;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_vec3 p = path[i].position;
        const ages_vec3 side = side_of(space, direction_at(space, path, point_count, i));
        const ages_vec3 other = dmath::scale(side, -1.0f);
        float w_left = max_half_width, w_right = max_half_width;
        for (uint32_t e = 0; e < edge_count; ++e) {
            w_left = cast(space, p, side, edges[e], w_left);
            w_right = cast(space, p, other, edges[e], w_right);
        }
        out[i].left = dmath::add(p, dmath::scale(side, w_left));
        out[i].right = dmath::add(p, dmath::scale(other, w_right));
    }
    return count;
}

ages_vec3 corridor_target(const SpaceMap& space, const ages_nav_path_point* path,
                          const ages_nav_corridor_slice* slices, uint32_t count, const ages_vec3& position,
                          const ages_vec3& target)
{
    if (count < 2) return target;
    // The agent's signed offset from the first segment.
    const ages_vec3 first_dir =
        dmath::normalize(flat(space, dmath::sub(path[1].position, path[0].position)), space.forward);
    const float offset = dmath::dot(dmath::sub(position, path[0].position), side_of(space, first_dir));

    // The segment the target lies on.
    uint32_t best = 0;
    float best_t = 0.0f, best_dist = -1.0f;
    for (uint32_t i = 0; i + 1 < count; ++i) {
        const ages_vec3 ab = flat(space, dmath::sub(path[i + 1].position, path[i].position));
        const float len_sq = dmath::length_sq(ab);
        float t = len_sq > 1.0e-12f ? dmath::dot(flat(space, dmath::sub(target, path[i].position)), ab) / len_sq
                                    : 0.0f;
        t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        const ages_vec3 on = dmath::lerp(path[i].position, path[i + 1].position, t);
        const float dist = dmath::length_sq(flat(space, dmath::sub(target, on)));
        if (best_dist < 0.0f || dist < best_dist) {
            best = i;
            best_t = t;
            best_dist = dist;
        }
    }

    // Widths there, interpolated between its two slices.
    const float left = dmath::distance(path[best].position, slices[best].left) * (1.0f - best_t) +
                       dmath::distance(path[best + 1].position, slices[best + 1].left) * best_t;
    const float right = dmath::distance(path[best].position, slices[best].right) * (1.0f - best_t) +
                        dmath::distance(path[best + 1].position, slices[best + 1].right) * best_t;
    const float clamped = offset > left ? left : (offset < -right ? -right : offset);
    const ages_vec3 dir = dmath::normalize(
        flat(space, dmath::sub(path[best + 1].position, path[best].position)), first_dir);
    return dmath::add(target, dmath::scale(side_of(space, dir), clamped));
}

ages_vec3 corridor_look_ahead(const SpaceMap& space, const ages_nav_path_point* path,
                              const ages_nav_corridor_slice* slices, uint32_t count, const ages_vec3& position,
                              float look_ahead)
{
    if (count < 2) return position;
    const ages_nav_epic_corridor c = {space.forward, space.right, 1.0f / space.units_per_meter, count, path, slices};
    ages_nav_epic_corridor_location here, ahead;
    ages_nav_epic_corridor_nearest(&c, &position, &here);
    if (here.portal < 0) return position;
    ages_nav_epic_corridor_advance(&c, &here, look_ahead, &ahead);
    // The extrapolation past the goal is not wanted.
    const ages_vec3 target = ahead.t > 1.0f ? path[count - 1].position : ahead.location;
    ages_vec3 seen;
    ages_nav_epic_corridor_visible(&c, &here, &position, &target, 0.0f, &seen);
    return seen;
}

}  // namespace nav
}  // namespace ages
