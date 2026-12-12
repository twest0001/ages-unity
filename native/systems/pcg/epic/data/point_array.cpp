// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Data/PCGBasePointData.cpp, Public/Helpers/PCGPointHelpers.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/data/point_array.hpp"

namespace ages {
namespace pcg {

bool distance_ratios(const Point& p, Vec3 position, Vec3* out)
{
    Vec3 local = xpoint_inverse(p.transform, position);
    local = local - (p.bounds_max + p.bounds_min) * 0.5;
    const Vec3 extents = (p.bounds_max - p.bounds_min) * 0.5;
    // ]-2+s, 2-s] is the valid range of values
    const double steep = p.steepness;
    const double lower = steep - 2.0, upper = 2.0 - steep;
    const double scale = dmax(2.0 - 2.0 * steep, kKindaSmall);
    for (int i = 0; i < 3; ++i) {
        const double v = comp(local, i) / comp(extents, i);
        if (!(v > lower && v <= upper)) return false;
        // [-s, +s] is the range where the density is 1 on that axis
        at(*out, i) = dmax(0.0, dabs(v) - steep) / scale;
    }
    return true;
}

double manhattan_density(const Point& p, Vec3 position)
{
    Vec3 r;
    if (!distance_ratios(p, position, &r)) return 0.0;
    return double(p.density) * (1 - r.x) * (1 - r.y) * (1 - r.z);
}

double inverse_euclidean_distance(const Point& p, Vec3 position)
{
    Vec3 r;
    if (!distance_ratios(p, position, &r)) return 0.0;
    return 1.0 - length(r);
}

double overlap_ratio(const Box& numerator, const Box& denominator)
{
    const Vec3 n = box_extent(numerator), d = box_extent(denominator);
    return (d.x > 0 ? n.x / d.x : 1.0) * (d.y > 0 ? n.y / d.y : 1.0) * (d.z > 0 ? n.z / d.z : 1.0);
}

namespace {

// Bounds of `b` after mapping every corner by `from` then the inverse of `to`.
Box box_relative(const Box& b, const Xform& from, const Xform& to)
{
    Box out = box_empty();
    for (int i = 0; i < 8; ++i) {
        const Vec3 corner = v3((i & 1) ? b.max.x : b.min.x, (i & 2) ? b.max.y : b.min.y, (i & 4) ? b.max.z : b.min.z);
        box_add(out, xpoint_inverse(to, xpoint(from, corner)));
    }
    return out;
}

}  // namespace

double volume_overlap(const Point& p, const Box& query_bounds, const Xform& query)
{
    const Box point_bounds = local_density_bounds(p);
    const Box in_query = box_relative(point_bounds, p.transform, query);
    const Box first = box_overlap(query_bounds, in_query);
    if (!box_valid(first)) return 0.0;
    const Box query_in_point = box_relative(query_bounds, query, p.transform);
    const Box second = box_overlap(query_in_point, point_bounds);
    if (!box_valid(second)) return 0.0;
    return dmin(overlap_ratio(first, query_bounds), overlap_ratio(second, query_in_point));
}

bool blend_contributions(const PointArray& points, const Contribution* items, uint32_t count, const Xform& query,
                         bool in_volume, const ProjectionFlags& flags, Point* out, uint32_t* max_index)
{
    double sum = 0, best = 0;
    uint32_t best_index = UINT32_MAX;
    for (uint32_t i = 0; i < count; ++i) {
        sum += items[i].value;
        if (items[i].value > best) {
            best = items[i].value;
            best_index = items[i].index;
        }
    }
    if (!(sum > 0)) return false;
    // Overlapping points must not sum to more than the whole volume.
    const double density_norm = sum > 1.0 ? 1.0 / sum : 1.0;

    Vec3 position = v3(0, 0, 0), scale = v3(0, 0, 0), lo = v3(0, 0, 0), hi = v3(0, 0, 0);
    Quat rotation = Quat{0, 0, 0, 0};
    Vec4 color = Vec4{0, 0, 0, 0};
    double density = 0, steepness = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const Point s = points.get(items[i].index);
        const double w = items[i].value / sum;
        position = position + s.transform.pos * w;
        const Quat q = s.transform.rot;
        const double sign =
            (rotation.x * q.x + rotation.y * q.y + rotation.z * q.z + rotation.w * q.w) * w >= 0 ? w : -w;
        rotation = Quat{rotation.x + q.x * sign, rotation.y + q.y * sign, rotation.z + q.z * sign, rotation.w + q.w * sign};
        scale = scale + s.transform.scale * w;
        if (!in_volume)
            density += manhattan_density(s, query.pos);
        else
            density += double(s.density) * (items[i].value * density_norm);
        lo = lo + s.bounds_min * w;
        hi = hi + s.bounds_max * w;
        color = Vec4{color.x + s.color.x * w, color.y + s.color.y * w, color.z + s.color.z * w, color.w + s.color.w * w};
        steepness += double(s.steepness) * w;
    }
    out->transform.pos = (flags.positions && in_volume) ? position : query.pos;
    out->transform.rot = flags.rotations ? qnormalize(rotation) : query.rot;
    out->transform.scale = flags.scales ? scale : query.scale;
    out->density = static_cast<float>(density);
    out->bounds_min = lo;
    out->bounds_max = hi;
    out->color = color;
    out->steepness = static_cast<float>(steepness);
    if (max_index) *max_index = best_index;
    return true;
}

}  // namespace pcg
}  // namespace ages
