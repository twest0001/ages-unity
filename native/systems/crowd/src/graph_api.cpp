// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Graph assets and graph queries: the table functions.

#include "crowd_core.h"

namespace ages {
namespace crowd {
namespace api {

namespace {

bool finite3(ages_vec3 v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

Frame frame_of(const ages_space& space)
{
    Frame f = {};
    f.up = space.up;
    f.forward = space.forward;
    f.right = space.right;
    f.units_per_meter = 1.0f / space.meters_per_unit;
    f.handedness = space.handedness;
    return f;
}

ages_result graph_and_lane(ages_plugin_ctx* ctx, uint64_t id, uint32_t lane, const Graph** out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    *out = find_graph(ctx, id);
    if (!*out) return AGES_ERR_NOT_FOUND;
    return lane < (*out)->lanes.size() ? AGES_OK : AGES_ERR_INVALID_ARG;
}

}  // namespace

ages_result AGES_CALL graph_build(ages_plugin_ctx* ctx, const ages_crowd_graph_desc* desc, const ages_writer* out)
{
    if (!ctx || !desc || !out || !out->write) return AGES_ERR_INVALID_ARG;
    if (desc->size < sizeof(*desc)) return AGES_ERR_INVALID_ARG;
    Graph g;
    graph_init(g, ctx->host);
    const ages_result r = graph_build_from_desc(ctx->host, frame_of(ctx->host.space()), *desc, g);
    return r == AGES_OK ? graph_write(ctx->host, g, out) : r;
}

ages_result AGES_CALL graph_register(ages_plugin_ctx* ctx, uint64_t graph_id, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (find_graph(ctx, graph_id)) return AGES_ERR_STATE;
    Graph* g = ctx->host.create<Graph>();
    if (!g) return AGES_ERR_OUT_OF_MEMORY;
    graph_init(*g, ctx->host);
    ages_result r = graph_read(blob, blob_size, *g);
    g->id = graph_id;
    if (r == AGES_OK && !ctx->graphs.push(g)) r = AGES_ERR_OUT_OF_MEMORY;
    if (r != AGES_OK) ctx->host.destroy(g);
    return r;
}

ages_result AGES_CALL graph_unregister(ages_plugin_ctx* ctx, uint64_t graph_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->graphs.size(); ++i) {
        Graph* g = ctx->graphs[i];
        if (g->id != graph_id) continue;
        if (g->users != 0) return AGES_ERR_STATE;
        ctx->host.destroy(g);
        ctx->graphs.remove_at(i);
        return AGES_OK;
    }
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL graph_info(ages_plugin_ctx* ctx, uint64_t graph_id, ages_crowd_graph_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    const Graph* g = find_graph(ctx, graph_id);
    if (!g) return AGES_ERR_NOT_FOUND;
    *out = {};
    out->size = sizeof(*out);
    out->version = AGES_CROWD_GRAPH_INFO_VERSION;
    out->zone_count = g->zones.size();
    out->lane_count = g->lanes.size();
    out->point_count = g->points.size();
    out->link_count = g->links.size();
    out->bounds_min = g->bounds_min;
    out->bounds_max = g->bounds_max;
    return AGES_OK;
}

ages_result AGES_CALL find_nearest_lanes(ages_plugin_ctx* ctx, uint64_t graph_id, const ages_vec3* positions,
                                         uint32_t count, float radius, const ages_crowd_tag_filter* filter,
                                         ages_crowd_lane_location* out)
{
    if (!ctx || (count && (!positions || !out)) || !__builtin_isfinite(radius) || radius < 0.0f)
        return AGES_ERR_INVALID_ARG;
    const Graph* g = find_graph(ctx, graph_id);
    if (!g) return AGES_ERR_NOT_FOUND;
    for (uint32_t i = 0; i < count; ++i) {
        out[i] = {};
        out[i].lane = AGES_CROWD_NO_LANE;
        if (finite3(positions[i])) graph_nearest(*g, positions[i], radius, filter, &out[i]);
    }
    return AGES_OK;
}

ages_result AGES_CALL lane_locations(ages_plugin_ctx* ctx, uint64_t graph_id, const ages_crowd_lane_ref* refs,
                                     uint32_t count, ages_crowd_lane_location* out)
{
    if (!ctx || (count && (!refs || !out))) return AGES_ERR_INVALID_ARG;
    const Graph* g = find_graph(ctx, graph_id);
    if (!g) return AGES_ERR_NOT_FOUND;
    for (uint32_t i = 0; i < count; ++i) {
        out[i] = {};
        out[i].lane = AGES_CROWD_NO_LANE;
        const uint32_t lane = refs[i].lane;
        float distance = refs[i].distance;
        if (lane >= g->lanes.size() || !__builtin_isfinite(distance)) continue;
        const float length = lane_length(*g, lane);
        distance = distance < 0.0f ? 0.0f : (distance > length ? length : distance);
        out[i].lane = lane;
        out[i].distance = distance;
        lane_sample(*g, lane, distance, &out[i].position, &out[i].direction, &out[i].up);
    }
    return AGES_OK;
}

ages_result AGES_CALL lane_info(ages_plugin_ctx* ctx, uint64_t graph_id, uint32_t lane, ages_crowd_lane_info* out)
{
    const Graph* g = nullptr;
    const ages_result r = graph_and_lane(ctx, graph_id, lane, &g);
    if (r != AGES_OK) return r;
    if (!out) return AGES_ERR_INVALID_ARG;
    const GraphLane& l = g->lanes[lane];
    out->zone = l.zone;
    out->width = l.width;
    out->length = lane_length(*g, lane);
    out->tags = l.tags;
    out->point_count = l.points_end - l.points_begin;
    out->link_count = l.links_end - l.links_begin;
    out->start_entry = l.start_entry;
    out->end_entry = l.end_entry;
    return AGES_OK;
}

ages_result AGES_CALL lane_links(ages_plugin_ctx* ctx, uint64_t graph_id, uint32_t lane, ages_crowd_link* out,
                                 uint32_t capacity, uint32_t* out_count)
{
    const Graph* g = nullptr;
    const ages_result r = graph_and_lane(ctx, graph_id, lane, &g);
    if (r != AGES_OK) return r;
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const GraphLane& l = g->lanes[lane];
    const uint32_t n = l.links_end - l.links_begin;
    *out_count = n;
    if (n > capacity) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < n; ++i) out[i] = g->links[l.links_begin + i];
    return AGES_OK;
}

ages_result AGES_CALL lane_points(ages_plugin_ctx* ctx, uint64_t graph_id, uint32_t lane, ages_vec3* out,
                                  uint32_t capacity, uint32_t* out_count)
{
    const Graph* g = nullptr;
    const ages_result r = graph_and_lane(ctx, graph_id, lane, &g);
    if (r != AGES_OK) return r;
    if (!out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    const GraphLane& l = g->lanes[lane];
    const uint32_t n = l.points_end - l.points_begin;
    *out_count = n;
    if (n > capacity) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < n; ++i) out[i] = g->points[l.points_begin + i].position;
    return AGES_OK;
}

ages_result AGES_CALL find_path(ages_plugin_ctx* ctx, uint64_t graph_id, const ages_crowd_lane_ref* start,
                                const ages_crowd_lane_ref* goal, const ages_crowd_tag_filter* filter,
                                uint32_t* out_lanes, uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !start || !goal || !out_count || (capacity && !out_lanes)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const Graph* g = find_graph(ctx, graph_id);
    if (!g) return AGES_ERR_NOT_FOUND;
    if (start->lane >= g->lanes.size() || goal->lane >= g->lanes.size() || !__builtin_isfinite(start->distance)
        || !__builtin_isfinite(goal->distance))
        return AGES_ERR_INVALID_ARG;
    Array<uint32_t> path;
    path.init(ctx->host, AGES_MEM_TEMP);
    const ages_result r = graph_find_path(*g, ctx->host, *start, *goal, filter, nullptr, path);
    if (r != AGES_OK) return r;
    *out_count = path.size();
    if (path.size() > capacity) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < path.size(); ++i) out_lanes[i] = path[i];
    return AGES_OK;
}

}  // namespace api
}  // namespace crowd
}  // namespace ages
