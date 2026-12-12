// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cubic Hermite splines, tessellated once into a polyline with a wave-plane grid
// over its segments for closest-point lookup.
#include "water_internal.hpp"

namespace ages {
namespace water {

namespace {

constexpr uint32_t kMaxPieces = 64;
constexpr float kChordErrorMeters = 0.05f;
constexpr uint32_t kBruteForceSegments = 64;
constexpr uint32_t kMaxGridSide = 128;

struct Segment {
    ages_vec3 p0, m0, p1, m1;
};

ages_vec3 hermite(const Segment& s, float t)
{
    const float t2 = t * t, t3 = t2 * t;
    ages_vec3 p = dmath::scale(s.p0, 2 * t3 - 3 * t2 + 1);
    p = dmath::add(p, dmath::scale(s.m0, t3 - 2 * t2 + t));
    p = dmath::add(p, dmath::scale(s.p1, -2 * t3 + 3 * t2));
    return dmath::add(p, dmath::scale(s.m1, t3 - t2));
}

ages_vec3 hermite_derivative(const Segment& s, float t)
{
    const float t2 = t * t;
    ages_vec3 p = dmath::scale(s.p0, 6 * t2 - 6 * t);
    p = dmath::add(p, dmath::scale(s.m0, 3 * t2 - 4 * t + 1));
    p = dmath::add(p, dmath::scale(s.p1, -6 * t2 + 6 * t));
    return dmath::add(p, dmath::scale(s.m1, 3 * t2 - 2 * t));
}

// Catmull-Rom: half the neighbours' difference, one-sided at open ends.
ages_vec3 auto_tangent(const ages_water_spline_point* p, uint32_t n, uint32_t i, bool closed)
{
    if (closed) return dmath::scale(dmath::sub(p[(i + 1) % n].position, p[(i + n - 1) % n].position), 0.5f);
    if (i == 0) return dmath::sub(p[1].position, p[0].position);
    if (i == n - 1) return dmath::sub(p[n - 1].position, p[n - 2].position);
    return dmath::scale(dmath::sub(p[i + 1].position, p[i - 1].position), 0.5f);
}

// The error of n straight pieces falls as 1 / n^2.
uint32_t piece_count(const Segment& s, float tolerance)
{
    float worst = 0;
    for (int k = 1; k <= 3; ++k) {
        const float t = 0.25f * float(k);
        const float e = dmath::distance(hermite(s, t), dmath::lerp(s.p0, s.p1, t));
        if (e > worst) worst = e;
    }
    const float n = dmath::sqrt(worst / tolerance);
    if (!(n > 1.0f)) return 1;
    if (n >= float(kMaxPieces)) return kMaxPieces;
    const uint32_t whole = uint32_t(n);
    return float(whole) < n ? whole + 1 : whole;
}

bool push_vertex(Spline& s, const Frame& frame, const Segment& seg, float t, const ages_water_spline_point& a,
                 const ages_water_spline_point& b)
{
    SplineVertex v;
    v.position = hermite(seg, t);
    v.direction = dmath::normalize(hermite_derivative(seg, t), dmath::normalize(dmath::sub(seg.p1, seg.p0), frame.forward));
    // The frame's up, made orthogonal to the flow.
    const ages_vec3 up = dmath::sub(frame.up, dmath::scale(v.direction, dmath::dot(frame.up, v.direction)));
    v.up = dmath::normalize(up, frame.up);
    v.x = dmath::dot(v.position, frame.forward);
    v.y = dmath::dot(v.position, frame.right);
    v.width = a.width + (b.width - a.width) * t;
    v.depth = a.depth + (b.depth - a.depth) * t;
    v.velocity = a.velocity + (b.velocity - a.velocity) * t;
    return s.vertices.push(v);
}

uint32_t cell_of(float v, float min, float cell, uint32_t cells)
{
    const float c = (v - min) / cell;
    if (!(c > 0.0f)) return 0;
    if (c >= float(cells - 1)) return cells - 1;
    return uint32_t(c);
}

// Fills cell_start / cell_items: every segment in every cell its box touches.
bool build_grid(Spline& s)
{
    const uint32_t segments = s.vertices.size() - 1;
    const float w = s.max_x - s.min_x, h = s.max_y - s.min_y;
    const float longest = w > h ? w : h;
    uint32_t side = uint32_t(dmath::sqrt(float(segments))) + 1;
    if (side > kMaxGridSide) side = kMaxGridSide;
    s.cell = longest > 0.0f ? longest / float(side) : 1.0f;
    s.cells_x = uint32_t(w / s.cell) + 1;
    s.cells_y = uint32_t(h / s.cell) + 1;
    if (s.cells_x > kMaxGridSide + 1) s.cells_x = kMaxGridSide + 1;
    if (s.cells_y > kMaxGridSide + 1) s.cells_y = kMaxGridSide + 1;
    if (!s.cell_start.resize(s.cells_x * s.cells_y + 1)) return false;

    // Two passes: count, then fill.
    for (int pass = 0; pass < 2; ++pass) {
        for (uint32_t i = 0; i < segments; ++i) {
            const SplineVertex& a = s.vertices[i];
            const SplineVertex& b = s.vertices[i + 1];
            const uint32_t x0 = cell_of(a.x < b.x ? a.x : b.x, s.min_x, s.cell, s.cells_x);
            const uint32_t x1 = cell_of(a.x < b.x ? b.x : a.x, s.min_x, s.cell, s.cells_x);
            const uint32_t y0 = cell_of(a.y < b.y ? a.y : b.y, s.min_y, s.cell, s.cells_y);
            const uint32_t y1 = cell_of(a.y < b.y ? b.y : a.y, s.min_y, s.cell, s.cells_y);
            for (uint32_t y = y0; y <= y1; ++y)
                for (uint32_t x = x0; x <= x1; ++x) {
                    const uint32_t c = y * s.cells_x + x;
                    if (pass == 0) ++s.cell_start[c + 1];
                    else s.cell_items[s.cell_start[c]++] = i;
                }
        }
        if (pass == 0) {
            for (uint32_t c = 1; c < s.cell_start.size(); ++c) s.cell_start[c] += s.cell_start[c - 1];
            if (!s.cell_items.resize(s.cell_start.back())) return false;
        } else {
            // Filling advanced each start to its end: shift back by one cell.
            for (uint32_t c = s.cell_start.size() - 1; c > 0; --c) s.cell_start[c] = s.cell_start[c - 1];
            s.cell_start[0] = 0;
        }
    }
    return true;
}

struct Best {
    float dist_sq;
    uint32_t segment;
    float t;
};

void try_segment(const Spline& s, uint32_t i, const ages_vec3& p, Best& best)
{
    const ages_vec3 a = s.vertices[i].position;
    const ages_vec3 ab = dmath::sub(s.vertices[i + 1].position, a);
    const float len_sq = dmath::length_sq(ab);
    float t = len_sq > 0.0f ? dmath::dot(dmath::sub(p, a), ab) / len_sq : 0.0f;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    const float d = dmath::distance_sq(p, dmath::add(a, dmath::scale(ab, t)));
    // Ties go to the lower segment, so the result does not depend on visit order.
    if (d < best.dist_sq || (d == best.dist_sq && i < best.segment)) best = {d, i, t};
}

} // namespace

bool spline_build(Spline& s, const Frame& frame, const ages_water_spline_point* points, uint32_t count, bool closed,
                  bool auto_tangents)
{
    s.vertices.clear();
    s.cell_start.clear();
    s.cell_items.clear();
    const float tolerance = kChordErrorMeters * frame.units_per_meter;
    const uint32_t segments = closed ? count : count - 1;
    for (uint32_t i = 0; i < segments; ++i) {
        const ages_water_spline_point& a = points[i];
        const ages_water_spline_point& b = points[(i + 1) % count];
        Segment seg;
        seg.p0 = a.position;
        seg.p1 = b.position;
        seg.m0 = auto_tangents ? auto_tangent(points, count, i, closed) : a.leave_tangent;
        seg.m1 = auto_tangents ? auto_tangent(points, count, (i + 1) % count, closed) : b.arrive_tangent;
        const uint32_t pieces = piece_count(seg, tolerance);
        for (uint32_t k = 0; k < pieces; ++k)
            if (!push_vertex(s, frame, seg, float(k) / float(pieces), a, b)) return false;
        if (i == segments - 1 && !push_vertex(s, frame, seg, 1.0f, a, b)) return false;
    }

    s.length = 0;
    s.min_x = s.max_x = s.vertices[0].x;
    s.min_y = s.max_y = s.vertices[0].y;
    for (uint32_t i = 0; i < s.vertices.size(); ++i) {
        const SplineVertex& v = s.vertices[i];
        if (v.x < s.min_x) s.min_x = v.x;
        if (v.x > s.max_x) s.max_x = v.x;
        if (v.y < s.min_y) s.min_y = v.y;
        if (v.y > s.max_y) s.max_y = v.y;
        if (i) s.length += dmath::distance(s.vertices[i - 1].position, v.position);
    }
    return build_grid(s);
}

void spline_closest(const Spline& s, const Frame& frame, const ages_vec3& position, SplineClosest& out)
{
    const uint32_t segments = s.vertices.size() - 1;
    Best best = {3.0e38f, 0, 0.0f};
    if (segments <= kBruteForceSegments) {
        for (uint32_t i = 0; i < segments; ++i) try_segment(s, i, position, best);
    } else {
        // Rings of cells around the query's (clamped) cell. A segment not seen
        // after ring r is at least r cells away in the plane, hence in 3D.
        const float px = dmath::dot(position, frame.forward), py = dmath::dot(position, frame.right);
        const int32_t cx = int32_t(cell_of(px, s.min_x, s.cell, s.cells_x));
        const int32_t cy = int32_t(cell_of(py, s.min_y, s.cell, s.cells_y));
        // Squared plane distance from the query to the segments' box; it adds to
        // the ring distance, so a far query stops early.
        const float ox = px < s.min_x ? s.min_x - px : (px > s.max_x ? px - s.max_x : 0.0f);
        const float oy = py < s.min_y ? s.min_y - py : (py > s.max_y ? py - s.max_y : 0.0f);
        const float outside_sq = ox * ox + oy * oy;
        const int32_t rings = int32_t(s.cells_x > s.cells_y ? s.cells_x : s.cells_y);
        for (int32_t r = 0; r < rings; ++r) {
            for (int32_t y = cy - r; y <= cy + r; ++y) {
                if (y < 0 || y >= int32_t(s.cells_y)) continue;
                const bool edge_row = y == cy - r || y == cy + r;
                for (int32_t x = cx - r; x <= cx + r; x += (edge_row || r == 0) ? 1 : 2 * r) {
                    if (x < 0 || x >= int32_t(s.cells_x)) continue;
                    const uint32_t c = uint32_t(y) * s.cells_x + uint32_t(x);
                    for (uint32_t k = s.cell_start[c]; k < s.cell_start[c + 1]; ++k)
                        try_segment(s, s.cell_items[k], position, best);
                }
            }
            const float reach = float(r) * s.cell;
            if (best.dist_sq <= outside_sq + reach * reach) break;
        }
    }

    const SplineVertex& a = s.vertices[best.segment];
    const SplineVertex& b = s.vertices[best.segment + 1];
    const float t = best.t;
    out.position = dmath::lerp(a.position, b.position, t);
    out.direction = dmath::normalize(dmath::lerp(a.direction, b.direction, t), a.direction);
    out.up = dmath::normalize(dmath::lerp(a.up, b.up, t), a.up);
    out.width = a.width + (b.width - a.width) * t;
    out.depth = a.depth + (b.depth - a.depth) * t;
    out.velocity = a.velocity + (b.velocity - a.velocity) * t;
    const float dx = dmath::dot(position, frame.forward) - (a.x + (b.x - a.x) * t);
    const float dy = dmath::dot(position, frame.right) - (a.y + (b.y - a.y) * t);
    out.plane_distance = dmath::sqrt(dx * dx + dy * dy);
}

} // namespace water
} // namespace ages
