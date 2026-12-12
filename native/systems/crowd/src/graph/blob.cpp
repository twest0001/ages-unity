// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The cooked lane graph: the core blob container with system name "crowd_graph".
// Graphs come from files, so loading checks every count, range and float.

#include <string.h>

#include "graph.h"

namespace ages {
namespace crowd {
namespace {

constexpr uint32_t kHead = AGES_FOURCC('H', 'E', 'A', 'D');
constexpr uint32_t kZones = AGES_FOURCC('Z', 'O', 'N', 'E');
constexpr uint32_t kLanes = AGES_FOURCC('L', 'A', 'N', 'E');
constexpr uint32_t kPoints = AGES_FOURCC('P', 'N', 'T', 'S');
constexpr uint32_t kLinks = AGES_FOURCC('L', 'I', 'N', 'K');
constexpr uint32_t kChunkVersion = 1;
constexpr uint32_t kMaxLinks = AGES_CROWD_MAX_LANES * 32u;

struct Head {
    uint32_t zone_count, lane_count, point_count, link_count;
    ages_vec3 bounds_min, bounds_max;
};
static_assert(sizeof(Head) == 40, "no padding");
static_assert(sizeof(GraphZone) == 36, "no padding");
static_assert(sizeof(GraphLane) == 36, "no padding");
static_assert(sizeof(GraphPoint) == 40, "no padding");

bool finite3(ages_vec3 v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

template <class T>
void write_chunk(BlobWriter& w, uint32_t tag, const Array<T>& a)
{
    w.begin_chunk(tag, kChunkVersion, AGES_CHUNK_REQUIRED);
    if (a.size()) w.write(a.data(), uint64_t(a.size()) * sizeof(T));
    w.end_chunk();
}

bool valid(const Graph& g)
{
    const uint32_t zones = g.zones.size(), lanes = g.lanes.size(), points = g.points.size(), links = g.links.size();
    if (!finite3(g.bounds_min) || !finite3(g.bounds_max)) return false;
    uint32_t next_lane = 0;
    for (uint32_t i = 0; i < zones; ++i) {
        const GraphZone& z = g.zones[i];
        if (z.lanes_begin != next_lane || z.lanes_end < z.lanes_begin || z.lanes_end > lanes) return false;
        if (!finite3(z.bounds_min) || !finite3(z.bounds_max)) return false;
        for (uint32_t k = z.lanes_begin; k < z.lanes_end; ++k)
            if (g.lanes[k].zone != i) return false;
        next_lane = z.lanes_end;
    }
    if (next_lane != lanes) return false;
    for (uint32_t i = 0; i < lanes; ++i) {
        const GraphLane& l = g.lanes[i];
        if (l.points_end > points || l.points_begin > l.points_end || l.points_end - l.points_begin < 2) return false;
        if (l.links_end > links || l.links_begin > l.links_end) return false;
        if (!(l.width > 0.0f) || !__builtin_isfinite(l.width)) return false;
        float last = 0.0f;
        for (uint32_t k = l.points_begin; k < l.points_end; ++k) {
            const GraphPoint& p = g.points[k];
            if (!finite3(p.position) || !finite3(p.tangent) || !finite3(p.up)) return false;
            if (!__builtin_isfinite(p.distance) || p.distance < last) return false;
            if (k == l.points_begin && p.distance != 0.0f) return false;
            last = p.distance;
        }
    }
    for (uint32_t i = 0; i < links; ++i) {
        const ages_crowd_link& l = g.links[i];
        if (l.lane >= lanes) return false;
        if (l.type != AGES_CROWD_LINK_OUTGOING && l.type != AGES_CROWD_LINK_INCOMING && l.type != AGES_CROWD_LINK_ADJACENT)
            return false;
    }
    return true;
}

}  // namespace

ages_result graph_write(const Host& host, const Graph& g, const ages_writer* out)
{
    BlobWriter w(host, "crowd_graph", AGES_CROWD_GRAPH_VERSION);
    const Head head = { g.zones.size(), g.lanes.size(), g.points.size(), g.links.size(), g.bounds_min, g.bounds_max };
    w.begin_chunk(kHead, kChunkVersion, AGES_CHUNK_REQUIRED);
    w.put(head);
    w.end_chunk();
    write_chunk(w, kZones, g.zones);
    write_chunk(w, kLanes, g.lanes);
    write_chunk(w, kPoints, g.points);
    write_chunk(w, kLinks, g.links);
    return w.finish(out);
}

ages_result graph_read(const void* blob, uint64_t size, Graph& out)
{
    BlobReader r;
    ages_result res = r.open(blob, size, "crowd_graph");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_CROWD_GRAPH_VERSION) return AGES_ERR_VERSION;

    Head head = {};
    uint32_t seen = 0;  // bit per chunk, in file order
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk)) {
        if (chunk.version != kChunkVersion) return AGES_ERR_VERSION;
        if (chunk.tag == kHead && seen == 0) {
            res = r.get(&head);
            if (res != AGES_OK) return res;
            if (head.lane_count > AGES_CROWD_MAX_LANES || head.zone_count > head.lane_count
                || head.point_count > AGES_CROWD_MAX_POINTS || head.link_count > kMaxLinks)
                return AGES_ERR_CORRUPT_DATA;
            seen |= 1u;
        } else if (chunk.tag == kZones && seen == 1u) {
            res = r.read_array(&out.zones, head.zone_count);
            seen |= 2u;
        } else if (chunk.tag == kLanes && seen == 3u) {
            res = r.read_array(&out.lanes, head.lane_count);
            seen |= 4u;
        } else if (chunk.tag == kPoints && seen == 7u) {
            res = r.read_array(&out.points, head.point_count);
            seen |= 8u;
        } else if (chunk.tag == kLinks && seen == 15u) {
            res = r.read_array(&out.links, head.link_count);
            seen |= 16u;
        } else {
            return AGES_ERR_CORRUPT_DATA;
        }
        if (res != AGES_OK) return res;
    }
    if (seen != 31u) return AGES_ERR_CORRUPT_DATA;
    out.bounds_min = head.bounds_min;
    out.bounds_max = head.bounds_max;
    return valid(out) ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace crowd
}  // namespace ages
