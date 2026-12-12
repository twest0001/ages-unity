// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/NavCorridor/Source/NavCorridor/Private/NavCorridor.cpp
//   (FindNearestLocationOnPath, AdvancePathLocation, ConstrainVisibility),
//   Engine/Source/Runtime/AIModule/Public/GeomUtils.h, Private/GeomUtils.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Queries on a path corridor. Changes from the original: portals are the path
// points with their corridor slices; the 2D plane is the host's (forward,
// right); maths is done in centimetres whatever the host unit, so the original
// thresholds hold. Building the corridor (portals, obstacle clipping,
// tapering), pinned points and hit tests are not ported. NOT YET COMPILED OR
// TESTED.

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_nav_epic.h"

namespace {

using namespace ages::dmath;

constexpr double kSmallNumber = 1.0e-4;  // UE_KINDA_SMALL_NUMBER

struct V2 {
    double x, y;  // forward, right, in centimetres
};

V2 plane(const ages_nav_epic_corridor& c, ages_vec3 p)
{
    const double k = double(c.meters_per_unit) * 100.0;
    return {double(dot(p, c.forward)) * k, double(dot(p, c.right)) * k};
}

V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
double cross2(V2 a, V2 b) { return a.x * b.y - a.y * b.x; }
double length_sq2(V2 a) { return a.x * a.x + a.y * a.y; }
double clamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

double tri_area(V2 a, V2 b, V2 c)
{
    const V2 ab = b - a, ac = c - a;
    return (ac.x * ab.y - ab.x * ac.y) * 0.5;
}

// (u, v) of `point` in the patch a, b, c, d: u runs a->b and d->c, v runs ab->dc.
V2 inverse_bilinear(V2 point, V2 a, V2 b, V2 c, V2 d)
{
    const V2 e = b - a, f = d - a, h = point - a;
    const V2 g = {a.x - b.x + c.x - d.x, a.y - b.y + c.y - d.y};
    double biggest = length_sq2(e) > length_sq2(f) ? length_sq2(e) : length_sq2(f);
    if (biggest < 1.0) biggest = 1.0;
    const double k = 1.0 / biggest;
    const double qa = cross2(g, f) * k;
    const double qb = (cross2(e, f) + cross2(h, g)) * k;
    const double qc = cross2(h, e) * k;

    double u = 0.0, v = 0.0;
    if (__builtin_fabs(qa) > kSmallNumber) {
        const double w = qb * qb - 4.0 * qa * qc;
        if (w < 0.0) return {-1.0, -1.0};
        v = (-qb - __builtin_sqrt(w)) / (2.0 * qa);
    } else if (__builtin_fabs(qb) > kSmallNumber) {
        v = -qc / qb;
    }
    const double dx = e.x + g.x * v, dy = e.y + g.y * v;
    if (__builtin_fabs(dx) > __builtin_fabs(dy))
        u = (h.x - f.x * v) / dx;
    else if (dy != 0.0)
        u = (h.y - f.y * v) / dy;
    return {u, v};
}

bool usable(const ages_nav_epic_corridor& c, const ages_nav_epic_corridor_location* at)
{
    return c.count >= 2 && at->portal >= 0 && uint32_t(at->portal) + 1 < c.count;
}

}  // namespace

extern "C" void ages_nav_epic_corridor_nearest(const ages_nav_epic_corridor* corridor, const ages_vec3* position,
                                               ages_nav_epic_corridor_location* out)
{
    const ages_nav_epic_corridor& c = *corridor;
    ages_nav_epic_corridor_location result = {-1, 0.0f, *position};
    double nearest = -1.0;
    const V2 p = plane(c, *position);
    for (uint32_t i = 0; i + 1 < c.count; ++i) {
        // Nearest in terms of progression rather than distance, so that inner
        // corners do not cause jumps.
        const ages_nav_corridor_slice& a = c.slices[i];
        const ages_nav_corridor_slice& b = c.slices[i + 1];
        V2 uv = inverse_bilinear(p, plane(c, a.left), plane(c, a.right), plane(c, b.right), plane(c, b.left));
        const float u = float(clamp01(uv.x)), v = float(clamp01(uv.y));
        const ages_vec3 section = lerp(lerp(a.left, a.right, u), lerp(b.left, b.right, u), v);
        const double distance = length_sq2(plane(c, section) - p);
        if (nearest < 0.0 || distance < nearest) {
            nearest = distance;
            result.portal = int32_t(i);
            result.t = v;
            result.location = lerp(c.path[i].position, c.path[i + 1].position, v);
            if (nearest < kSmallNumber) break;
        }
    }
    *out = result;
}

extern "C" void ages_nav_epic_corridor_advance(const ages_nav_epic_corridor* corridor,
                                               const ages_nav_epic_corridor_location* from, float advance,
                                               ages_nav_epic_corridor_location* out)
{
    const ages_nav_epic_corridor& c = *corridor;
    if (!usable(c, from) || !(advance > 0.0f)) {
        *out = *from;
        return;
    }
    ages_vec3 current = from->location;
    float so_far = 0.0f;
    for (uint32_t i = uint32_t(from->portal) + 1; i < c.count; ++i) {
        const float section = distance(current, c.path[i].position);
        if (so_far + section > advance) {
            const float t = (advance - so_far) / section;
            *out = {int32_t(i) - 1, t, lerp(current, c.path[i].position, t)};
            return;
        }
        so_far += section;
        current = c.path[i].position;
    }
    // Past the end: extrapolate the last segment.
    const ages_vec3 a = c.path[c.count - 2].position, b = c.path[c.count - 1].position;
    const float section = distance(a, b);
    const float t = section > 0.0f ? 1.0f + (advance - so_far) / section : 1.0f;
    *out = {int32_t(c.count) - 2, t, lerp(a, b, t)};
}

extern "C" void ages_nav_epic_corridor_visible(const ages_nav_epic_corridor* corridor,
                                               const ages_nav_epic_corridor_location* at, const ages_vec3* source,
                                               const ages_vec3* target, float force_look_ahead, ages_vec3* out)
{
    const ages_nav_epic_corridor& c = *corridor;
    if (!usable(c, at)) {
        *out = *source;
        return;
    }
    const double k = double(c.meters_per_unit) * 100.0;
    const V2 from = plane(c, *source);
    const double force = double(force_look_ahead) * k;
    const double search_sq = force > kSmallNumber ? force * force : length_sq2(plane(c, *target) - from);

    // The visibility cone up to the target.
    bool left_done = false, right_done = false;
    ages_vec3 left = c.slices[at->portal + 1].left, right = c.slices[at->portal + 1].right;
    double left_sq = length_sq2(plane(c, left) - from), right_sq = length_sq2(plane(c, right) - from);
    for (uint32_t i = uint32_t(at->portal) + 2; i < c.count; ++i) {
        const ages_nav_corridor_slice& slice = c.slices[i];
        const double l = length_sq2(plane(c, slice.left) - from), r = length_sq2(plane(c, slice.right) - from);
        left_done = left_done || l > search_sq;
        right_done = right_done || r > search_sq;
        if (!left_done && tri_area(from, plane(c, left), plane(c, slice.left)) <= 0.0) {
            left = slice.left;
            left_sq = l;
        }
        if (!right_done && tri_area(from, plane(c, right), plane(c, slice.right)) >= 0.0) {
            right = slice.right;
            right_sq = r;
        }
        if (left_done && right_done) break;
    }
    // A collapsed cone: take the closer corner.
    if (tri_area(from, plane(c, left), plane(c, right)) > 0.0) {
        if (left_sq < right_sq)
            right = left;
        else
            left = right;
    }
    ages_vec3 result = *target;
    if (left_sq < search_sq && tri_area(from, plane(c, left), plane(c, result)) > 0.0) result = left;
    if (right_sq < search_sq && tri_area(from, plane(c, right), plane(c, result)) < 0.0) result = right;
    *out = result;
}
