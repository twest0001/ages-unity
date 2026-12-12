// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/ZoneGraph/Source/ZoneGraph/Private/ZoneShapeUtilities.cpp, ZoneGraphBuilder.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: engine types removed; vectors follow the host's up axis and
// handedness; curve flattening uses a fixed segment count from the control
// polygon; spline shapes only (polygon shapes are milestone 2); lane ends are
// matched with a sorted sweep instead of a hash grid.

#include <stdlib.h>

#include "src/graph/graph.h"

namespace ages {
namespace crowd {
namespace {

namespace dm = ages::dmath;

constexpr uint32_t kMaxSegmentsPerCurve = 256;
constexpr float kMaxMiter = 20.0f;

bool finite3(ages_vec3 v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

ages_vec3 neg(ages_vec3 v) { return dm::v3(-v.x, -v.y, -v.z); }

// "Right" of `forward` for a given local up.
ages_vec3 side_of(const Frame& f, ages_vec3 up, ages_vec3 forward)
{
    const ages_vec3 c = dm::cross(up, forward);
    return f.handedness == AGES_HANDED_LEFT ? c : neg(c);
}

struct CurvePoint {
    ages_vec3 position;
    ages_vec3 up;
    ages_vec3 right;  // mitred: position + right * offset is the offset curve
};

struct EndPoint {
    ages_vec3 position;
    uint32_t lane;
    uint32_t at_end;  // 0 = the lane's start
};

struct PendingLink {
    uint32_t source;
    ages_crowd_link link;
};

int compare_ends(const void* a, const void* b)
{
    const EndPoint& x = *static_cast<const EndPoint*>(a);
    const EndPoint& y = *static_cast<const EndPoint*>(b);
    if (x.position.x != y.position.x) return x.position.x < y.position.x ? -1 : 1;
    if (x.lane != y.lane) return x.lane < y.lane ? -1 : 1;
    return int(x.at_end) - int(y.at_end);
}

struct Builder {
    const Host& host;
    const Frame& frame;
    const ages_crowd_graph_desc& desc;
    Graph& graph;
    float tolerance;
    float snap;
    float min_cos;
    Array<CurvePoint> curve;
    Array<ages_vec3> normals;
    Array<PendingLink> internal_links;  // ascending source lane

    Builder(const Host& h, const Frame& f, const ages_crowd_graph_desc& d, Graph& g)
        : host(h), frame(f), desc(d), graph(g), curve(h, AGES_MEM_TEMP), normals(h, AGES_MEM_TEMP),
          internal_links(h, AGES_MEM_TEMP)
    {
        const float unit = f.units_per_meter;
        tolerance = d.tessellation_tolerance > 0.0f ? d.tessellation_tolerance : 0.05f * unit;
        snap = d.snap_distance > 0.0f ? d.snap_distance : 0.02f * unit;
        min_cos = dm::cos(d.snap_angle > 0.0f ? d.snap_angle : dm::kPi * 0.5f);
    }

    ages_result fail(const char* what, uint32_t index) const
    {
        host.logf(AGES_LOG_ERROR, "crowd", "graph_build: %s (element %u)", what, index);
        return AGES_ERR_INVALID_ARG;
    }

    ages_vec3 point_up(const ages_crowd_shape_point& p) const { return dm::normalize(p.up, frame.up); }

    // Appends one cubic segment, without its first point.
    bool flatten_segment(const ages_crowd_shape_point& a, const ages_crowd_shape_point& b)
    {
        const ages_vec3 p0 = a.position, p3 = b.position;
        const ages_vec3 p1 = a.type == AGES_CROWD_POINT_BEZIER ? dm::add(p0, a.out_tangent) : p0;
        const ages_vec3 p2 = b.type == AGES_CROWD_POINT_BEZIER ? dm::add(p3, b.in_tangent) : p3;
        const bool straight = a.type != AGES_CROWD_POINT_BEZIER && b.type != AGES_CROWD_POINT_BEZIER;
        uint32_t steps = 1;
        if (!straight) {
            const float d1 = dm::length(dm::add(dm::sub(p0, dm::scale(p1, 2.0f)), p2));
            const float d2 = dm::length(dm::add(dm::sub(p1, dm::scale(p2, 2.0f)), p3));
            const float n = dm::sqrt(0.75f * (d1 > d2 ? d1 : d2) / tolerance);
            steps = n >= float(kMaxSegmentsPerCurve) ? kMaxSegmentsPerCurve : uint32_t(n) + 1u;
        }
        const ages_vec3 up_a = point_up(a), up_b = point_up(b);
        for (uint32_t i = 1; i <= steps; ++i) {
            const float t = float(i) / float(steps), s = 1.0f - t;
            ages_vec3 p = dm::scale(p0, s * s * s);
            p = dm::add(p, dm::scale(p1, 3.0f * s * s * t));
            p = dm::add(p, dm::scale(p2, 3.0f * s * t * t));
            p = dm::add(p, dm::scale(p3, t * t * t));
            const CurvePoint c = { p, dm::normalize(dm::lerp(up_a, up_b, t), up_a), { 0, 0, 0 } };
            // Drop degenerate segments.
            if (dm::distance_sq(c.position, curve.back().position) < 1e-8f * frame.units_per_meter * frame.units_per_meter)
                continue;
            if (!curve.push(c)) return false;
        }
        return true;
    }

    // Direction of the curve leaving `a`, or arriving at `b`.
    static ages_vec3 leaving(const ages_crowd_shape_point& a, ages_vec3 fallback)
    {
        if (a.type == AGES_CROWD_POINT_BEZIER && dm::length_sq(a.out_tangent) > 0.0f)
            return dm::normalize(a.out_tangent, fallback);
        return fallback;
    }
    static ages_vec3 arriving(const ages_crowd_shape_point& b, ages_vec3 fallback)
    {
        if (b.type == AGES_CROWD_POINT_BEZIER && dm::length_sq(b.in_tangent) > 0.0f)
            return dm::normalize(neg(b.in_tangent), fallback);
        return fallback;
    }

    void calculate_miters()
    {
        const uint32_t n = curve.size();
        curve[0].right = normals[0];
        for (uint32_t i = 1; i + 1 < n; ++i) {
            const ages_vec3 avg = dm::scale(dm::add(normals[i - 1], normals[i]), 0.5f);
            const float len_sq = dm::length_sq(avg);
            if (len_sq > 1e-4f) {
                float s = 1.0f / len_sq;
                if (s > kMaxMiter) s = kMaxMiter;
                if (s < 1.0f - 1e-4f) s = 1.0f;
                curve[i].right = dm::scale(avg, s);
            } else {
                curve[i].right = normals[i];
            }
        }
        curve[n - 1].right = normals[n - 1];
    }

    ages_result add_shape(uint32_t shape_index)
    {
        const ages_crowd_shape& shape = desc.shapes[shape_index];
        if (shape.type == AGES_CROWD_SHAPE_POLYGON) return AGES_ERR_UNSUPPORTED;
        if (shape.type != AGES_CROWD_SHAPE_SPLINE) return fail("unknown shape type", shape_index);
        if (shape.profile >= desc.profile_count) return fail("shape profile out of range", shape_index);
        if (shape.point_count < 2 || shape.point_count > AGES_CROWD_MAX_POINTS_PER_SHAPE
            || shape.first_point > desc.point_count || shape.point_count > desc.point_count - shape.first_point)
            return fail("shape point range", shape_index);
        const ages_crowd_lane_profile& profile = desc.profiles[shape.profile];
        if (profile.lane_count < 1 || profile.lane_count > AGES_CROWD_MAX_LANES_PER_PROFILE
            || profile.first_lane > desc.lane_count || profile.lane_count > desc.lane_count - profile.first_lane)
            return fail("profile lane range", shape.profile);

        const ages_crowd_shape_point* pts = desc.points + shape.first_point;
        for (uint32_t i = 0; i < shape.point_count; ++i) {
            const ages_crowd_shape_point& p = pts[i];
            if (!finite3(p.position) || !finite3(p.in_tangent) || !finite3(p.out_tangent) || !finite3(p.up))
                return fail("non-finite shape point", shape.first_point + i);
        }

        // Flatten.
        const bool closed = (shape.flags & AGES_CROWD_SHAPE_CLOSED) != 0 && shape.point_count > 2;
        curve.clear();
        const CurvePoint first = { pts[0].position, point_up(pts[0]), { 0, 0, 0 } };
        if (!curve.push(first)) return AGES_ERR_OUT_OF_MEMORY;
        const uint32_t segments = closed ? shape.point_count : shape.point_count - 1;
        for (uint32_t i = 0; i < segments; ++i) {
            if (!flatten_segment(pts[i], pts[(i + 1) % shape.point_count])) return AGES_ERR_OUT_OF_MEMORY;
        }
        const uint32_t n = curve.size();
        if (n < 2) return fail("shape has no length", shape_index);

        // Edge normals, with the end normals taken from the end handles.
        if (!normals.resize(n)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i + 1 < n; ++i) {
            const ages_vec3 fwd = dm::sub(curve[i + 1].position, curve[i].position);
            normals[i] = dm::normalize(side_of(frame, curve[i].up, fwd), frame.right);
        }
        normals[n - 1] = normals[n - 2];

        const ages_vec3 chord_start = dm::normalize(dm::sub(curve[1].position, curve[0].position), frame.forward);
        const ages_vec3 chord_end = dm::normalize(dm::sub(curve[n - 1].position, curve[n - 2].position), frame.forward);
        const ages_vec3 start_dir = closed ? chord_start : leaving(pts[0], chord_start);
        const ages_vec3 end_dir = closed ? chord_end
            : arriving(pts[shape.point_count - 1], chord_end);
        normals[0] = dm::normalize(side_of(frame, curve[0].up, start_dir), normals[0]);
        normals[n - 1] = dm::normalize(side_of(frame, curve[n - 1].up, end_dir), normals[n - 1]);
        calculate_miters();

        // Lanes. A reversed profile mirrors the order and flips directions.
        const bool reverse = (shape.flags & AGES_CROWD_SHAPE_REVERSE_PROFILE) != 0;
        ages_crowd_lane_desc lanes[AGES_CROWD_MAX_LANES_PER_PROFILE] = {};
        float total = 0.0f;
        for (uint32_t i = 0; i < profile.lane_count; ++i) {
            ages_crowd_lane_desc d = desc.lanes[profile.first_lane + (reverse ? profile.lane_count - 1 - i : i)];
            if (!(d.width > 0.0f) || !__builtin_isfinite(d.width) || d.direction > AGES_CROWD_LANE_BACKWARD)
                return fail("lane width or direction", profile.first_lane + i);
            if (reverse && d.direction != AGES_CROWD_LANE_NONE)
                d.direction = d.direction == AGES_CROWD_LANE_FORWARD ? AGES_CROWD_LANE_BACKWARD : AGES_CROWD_LANE_FORWARD;
            lanes[i] = d;
            total += d.width;
        }

        GraphZone zone = {};
        zone.tags = shape.tags;
        zone.lanes_begin = graph.lanes.size();
        zone.bounds_min = dm::v3(3.4e38f, 3.4e38f, 3.4e38f);
        zone.bounds_max = dm::v3(-3.4e38f, -3.4e38f, -3.4e38f);
        const float half = total * 0.5f;
        float cursor = 0.0f;
        for (uint32_t i = 0; i < profile.lane_count; ++i) {
            const ages_crowd_lane_desc& d = lanes[i];
            if (d.direction == AGES_CROWD_LANE_NONE) {
                cursor += d.width;
                continue;
            }
            const bool backward = d.direction == AGES_CROWD_LANE_BACKWARD;
            const float offset = half - (cursor + d.width * 0.5f);  // profile order runs right to left
            cursor += d.width;

            const uint32_t lane_index = graph.lanes.size();
            if (lane_index >= AGES_CROWD_MAX_LANES || n > AGES_CROWD_MAX_POINTS - graph.points.size())
                return fail("graph too large", shape_index);

            GraphLane lane = {};
            lane.width = d.width;
            lane.tags = d.tags | shape.tags;
            lane.zone = graph.zones.size();
            lane.start_entry = backward ? shape.point_count - 1 : 0;
            lane.end_entry = backward ? 0 : shape.point_count - 1;
            lane.points_begin = graph.points.size();

            for (uint32_t j = 0; j < n; ++j) {
                const CurvePoint& c = curve[backward ? n - 1 - j : j];
                GraphPoint p = {};
                p.position = dm::add(c.position, dm::scale(c.right, offset));
                p.up = c.up;
                if (!graph.points.push(p)) return AGES_ERR_OUT_OF_MEMORY;
            }
            lane.points_end = graph.points.size();

            float distance = 0.0f;
            for (uint32_t j = lane.points_begin; j < lane.points_end; ++j) {
                GraphPoint& p = graph.points[j];
                if (j > lane.points_begin) distance += dm::distance(p.position, graph.points[j - 1].position);
                p.distance = distance;
                if (j == lane.points_begin) {
                    p.tangent = backward ? neg(end_dir) : start_dir;
                } else if (j + 1 == lane.points_end) {
                    p.tangent = backward ? neg(start_dir) : end_dir;
                } else {
                    p.tangent = dm::normalize(dm::sub(graph.points[j + 1].position, graph.points[j - 1].position),
                                              frame.forward);
                }
                const float r = d.width * 0.5f;
                zone.bounds_min = dm::v3(min_f(zone.bounds_min.x, p.position.x - r),
                                         min_f(zone.bounds_min.y, p.position.y - r),
                                         min_f(zone.bounds_min.z, p.position.z - r));
                zone.bounds_max = dm::v3(max_f(zone.bounds_max.x, p.position.x + r),
                                         max_f(zone.bounds_max.y, p.position.y + r),
                                         max_f(zone.bounds_max.z, p.position.z + r));
            }
            if (!graph.lanes.push(lane)) return AGES_ERR_OUT_OF_MEMORY;

            // Adjacent links: the next lane of the profile is on the left of a
            // forward lane and on the right of a backward one.
            const uint32_t next_side = backward ? AGES_CROWD_LINK_RIGHT : AGES_CROWD_LINK_LEFT;
            const uint32_t prev_side = backward ? AGES_CROWD_LINK_LEFT : AGES_CROWD_LINK_RIGHT;
            if (i > 0 && lanes[i - 1].direction != AGES_CROWD_LANE_NONE) {
                const uint32_t opp = lanes[i - 1].direction != d.direction ? AGES_CROWD_LINK_OPPOSITE : 0u;
                const PendingLink l = { lane_index, { lane_index - 1, AGES_CROWD_LINK_ADJACENT, prev_side | opp } };
                if (!internal_links.push(l)) return AGES_ERR_OUT_OF_MEMORY;
            }
            if (i + 1 < profile.lane_count && lanes[i + 1].direction != AGES_CROWD_LANE_NONE) {
                const uint32_t opp = lanes[i + 1].direction != d.direction ? AGES_CROWD_LINK_OPPOSITE : 0u;
                const PendingLink l = { lane_index, { lane_index + 1, AGES_CROWD_LINK_ADJACENT, next_side | opp } };
                if (!internal_links.push(l)) return AGES_ERR_OUT_OF_MEMORY;
            }
            if (closed) {
                const PendingLink out = { lane_index, { lane_index, AGES_CROWD_LINK_OUTGOING, 0u } };
                const PendingLink in = { lane_index, { lane_index, AGES_CROWD_LINK_INCOMING, 0u } };
                if (!internal_links.push(out) || !internal_links.push(in)) return AGES_ERR_OUT_OF_MEMORY;
            }
        }
        zone.lanes_end = graph.lanes.size();
        if (zone.lanes_end == zone.lanes_begin) return fail("profile has only spacer lanes", shape.profile);
        return graph.zones.push(zone) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    }

    // Links lanes whose ends meet.
    ages_result connect_lanes()
    {
        const uint32_t lane_count = graph.lanes.size();
        Array<EndPoint> ends(host, AGES_MEM_TEMP);
        if (!ends.resize(lane_count * 2)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < lane_count; ++i) {
            const GraphLane& lane = graph.lanes[i];
            ends[i * 2] = { graph.points[lane.points_begin].position, i, 0u };
            ends[i * 2 + 1] = { graph.points[lane.points_end - 1].position, i, 1u };
        }
        if (ends.size()) qsort(ends.data(), ends.size(), sizeof(EndPoint), compare_ends);

        Array<ages_crowd_link> found(host, AGES_MEM_TEMP);
        uint32_t next_internal = 0;
        for (uint32_t i = 0; i < lane_count; ++i) {
            GraphLane& lane = graph.lanes[i];
            lane.links_begin = graph.links.size();
            while (next_internal < internal_links.size() && internal_links[next_internal].source == i) {
                if (!graph.links.push(internal_links[next_internal++].link)) return AGES_ERR_OUT_OF_MEMORY;
            }
            for (uint32_t side = 0; side < 2; ++side) {
                const GraphPoint& mine = graph.points[side ? lane.points_end - 1 : lane.points_begin];
                // First end with x >= mine.x - snap.
                uint32_t lo = 0, hi = ends.size();
                while (lo < hi) {
                    const uint32_t mid = lo + (hi - lo) / 2;
                    if (ends[mid].position.x < mine.position.x - snap) lo = mid + 1;
                    else hi = mid;
                }
                found.clear();
                for (uint32_t k = lo; k < ends.size() && ends[k].position.x <= mine.position.x + snap; ++k) {
                    const EndPoint& other = ends[k];
                    if (other.lane == i || dm::distance_sq(other.position, mine.position) >= snap * snap) continue;
                    const GraphLane& dest = graph.lanes[other.lane];
                    if ((lane.tags & dest.tags) == 0) continue;
                    ages_crowd_link link = { other.lane, 0u, 0u };
                    const bool same_zone = lane.zone == dest.zone;
                    if (!same_zone && other.at_end != side) {
                        const GraphPoint& theirs = graph.points[other.at_end ? dest.points_end - 1 : dest.points_begin];
                        if (dm::dot(mine.tangent, theirs.tangent) < min_cos) continue;
                        link.type = side ? AGES_CROWD_LINK_OUTGOING : AGES_CROWD_LINK_INCOMING;
                    } else if (same_zone && other.at_end == side) {
                        link.type = AGES_CROWD_LINK_ADJACENT;
                        link.flags = side ? AGES_CROWD_LINK_MERGING : AGES_CROWD_LINK_SPLITTING;
                    } else {
                        continue;
                    }
                    // Keep ascending lane order.
                    uint32_t at = found.size();
                    while (at > 0 && found[at - 1].lane > link.lane) --at;
                    if (!found.insert(at, link)) return AGES_ERR_OUT_OF_MEMORY;
                }
                if (!graph.links.append(found.data(), found.size())) return AGES_ERR_OUT_OF_MEMORY;
            }
            lane.links_end = graph.links.size();
        }
        return AGES_OK;
    }
};

}  // namespace

ages_result graph_build_from_desc(const Host& host, const Frame& frame, const ages_crowd_graph_desc& desc, Graph& out)
{
    if ((desc.shape_count && !desc.shapes) || (desc.point_count && !desc.points)
        || (desc.profile_count && !desc.profiles) || (desc.lane_count && !desc.lanes))
        return AGES_ERR_INVALID_ARG;
    if (!__builtin_isfinite(desc.tessellation_tolerance) || !__builtin_isfinite(desc.snap_distance)
        || !__builtin_isfinite(desc.snap_angle) || desc.shape_count > AGES_CROWD_MAX_LANES)
        return AGES_ERR_INVALID_ARG;

    Builder b(host, frame, desc, out);
    for (uint32_t i = 0; i < desc.shape_count; ++i) {
        const ages_result r = b.add_shape(i);
        if (r != AGES_OK) return r;
    }
    const ages_result r = b.connect_lanes();
    if (r != AGES_OK) return r;

    out.bounds_min = out.bounds_max = dm::v3(0.0f, 0.0f, 0.0f);
    for (uint32_t i = 0; i < out.zones.size(); ++i) {
        const GraphZone& z = out.zones[i];
        if (i == 0) {
            out.bounds_min = z.bounds_min;
            out.bounds_max = z.bounds_max;
            continue;
        }
        out.bounds_min = dm::v3(min_f(out.bounds_min.x, z.bounds_min.x),
                                min_f(out.bounds_min.y, z.bounds_min.y),
                                min_f(out.bounds_min.z, z.bounds_min.z));
        out.bounds_max = dm::v3(max_f(out.bounds_max.x, z.bounds_max.x),
                                max_f(out.bounds_max.y, z.bounds_max.y),
                                max_f(out.bounds_max.z, z.bounds_max.z));
    }
    return AGES_OK;
}

}  // namespace crowd
}  // namespace ages
