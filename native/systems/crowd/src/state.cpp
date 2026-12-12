// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The state blob: the world pool, then per world WRLD, AGNT, LANE and DSTB
// chunks. Graphs and agent types are host assets and are not saved: the host
// registers them in the new context first. Agent rows are written raw, so a
// change to AgentRow needs a new schema.

#include "crowd_core.h"

namespace ages {
namespace crowd {
namespace {

constexpr uint32_t kWorldPool = AGES_FOURCC('W', 'P', 'O', 'L');
constexpr uint32_t kWorld = AGES_FOURCC('W', 'R', 'L', 'D');
constexpr uint32_t kAgents = AGES_FOURCC('A', 'G', 'N', 'T');
constexpr uint32_t kLanes = AGES_FOURCC('L', 'A', 'N', 'E');
constexpr uint32_t kDisturbances = AGES_FOURCC('D', 'S', 'T', 'B');
constexpr uint32_t kChunkVersion = 1;

struct WorldHeader {
    uint64_t graph_id;
    uint64_t seed;
    double time;
    uint32_t agent_capacity, obstacle_capacity, event_capacity, events_dropped;
    uint32_t obstacle_count, event_count, lane_count;
    float cell_size;
    ages_crowd_lod_params lod;
};
static_assert(sizeof(WorldHeader) == 144, "no padding");

bool save_world(const World& w, BlobWriter& b)
{
    WorldHeader h = {};
    h.graph_id = w.graph->id;
    h.seed = w.seed;
    h.time = w.time;
    h.agent_capacity = w.rows.size();
    h.obstacle_capacity = w.obstacle_capacity;
    h.event_capacity = w.event_capacity;
    h.events_dropped = w.events_dropped;
    h.obstacle_count = w.obstacles.size();
    h.event_count = w.events.size();
    h.lane_count = w.lane_closed.size();
    h.cell_size = w.cell_size;
    h.lod = w.lod;

    b.begin_chunk(kWorld, kChunkVersion, AGES_CHUNK_REQUIRED);
    b.put(h);
    if (h.obstacle_count) b.write(w.obstacles.data(), uint64_t(h.obstacle_count) * sizeof(ages_crowd_obstacle));
    if (h.event_count) b.write(w.events.data(), uint64_t(h.event_count) * sizeof(ages_crowd_event));
    if (h.lane_count) b.write(w.lane_closed.data(), h.lane_count);
    b.end_chunk();

    b.begin_chunk(kAgents, kChunkVersion, AGES_CHUNK_REQUIRED);
    const uint32_t row_size = sizeof(AgentRow);
    b.put(row_size);
    w.agents.save(b);
    for (uint32_t s = 0; s < w.agents.slot_count(); ++s)
        if (w.agents.id_of_index(s) != AGES_NULL_ID) b.put(w.rows[s]);
    b.end_chunk();

    b.begin_chunk(kLanes, kChunkVersion, AGES_CHUNK_REQUIRED);
    if (!sim_save_lanes(w, b)) return false;
    b.end_chunk();

    b.begin_chunk(kDisturbances, kChunkVersion);
    if (!sim_save_disturbances(w, b)) return false;
    b.end_chunk();
    return b.ok();
}

// Reads WRLD (the current chunk) and creates the world.
ages_result load_header(ages_plugin_ctx* ctx, BlobReader& b, World** out)
{
    WorldHeader h;
    if (b.get(&h) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    if (h.agent_capacity == 0 || h.agent_capacity > AGES_CROWD_MAX_AGENTS
        || h.obstacle_capacity > AGES_CROWD_MAX_OBSTACLES || h.event_capacity > (1u << 20)
        || h.obstacle_count > h.obstacle_capacity || h.event_count > h.event_capacity
        || !__builtin_isfinite(h.time) || !__builtin_isfinite(h.cell_size) || h.cell_size < 0.0f
        || !sim_lod_params_valid(h.lod))
        return AGES_ERR_CORRUPT_DATA;
    Graph* graph = find_graph(ctx, h.graph_id);
    if (!graph) return AGES_ERR_NOT_FOUND;
    if (graph->lanes.size() != h.lane_count) return AGES_ERR_VERSION;  // the graph asset changed
    World* w = make_world(ctx, graph, h.seed, h.agent_capacity, h.obstacle_capacity, h.event_capacity, h.cell_size);
    if (!w) return AGES_ERR_OUT_OF_MEMORY;
    *out = w;  // owned by the caller from here, also on failure
    w->time = h.time;
    w->events_dropped = h.events_dropped;
    w->lod = h.lod;
    ages_result r = b.read_array(&w->obstacles, h.obstacle_count);
    if (r == AGES_OK) r = b.read_array(&w->events, h.event_count);
    if (r == AGES_OK) r = b.read_array(&w->lane_closed, h.lane_count);
    return r;
}

// Reads AGNT (the current chunk).
ages_result load_agents(ages_plugin_ctx* ctx, BlobReader& b, World& w)
{
    uint32_t row_size = 0;
    if (b.get(&row_size) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
    if (row_size != sizeof(AgentRow)) return AGES_ERR_VERSION;
    const ages_result r = w.agents.load(b);
    if (r != AGES_OK) return r;
    if (w.agents.slot_count() > w.rows.size()) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t s = 0; s < w.agents.slot_count(); ++s) {
        if (w.agents.id_of_index(s) == AGES_NULL_ID) continue;
        AgentRow row;
        if (b.get(&row) != AGES_OK) return AGES_ERR_CORRUPT_DATA;
        const int32_t type = find_type(ctx, row.type_id);
        if (type < 0) return AGES_ERR_NOT_FOUND;
        row.type_index = uint32_t(type);
        if ((row.flags & AGES_CROWD_AGENT_ALIVE) == 0 || !sim_row_valid(w, row)) return AGES_ERR_CORRUPT_DATA;
        w.rows[s] = row;
        ++ctx->types[uint32_t(type)].users;
    }
    return AGES_OK;
}

ages_result load_chunks(ages_plugin_ctx* ctx, BlobReader& b)
{
    ages_state_chunk chunk;
    if (!b.next_chunk(&chunk) || chunk.tag != kWorldPool || chunk.version != kChunkVersion)
        return AGES_ERR_CORRUPT_DATA;
    ages_result r = ctx->world_pool.load(b);
    if (r != AGES_OK) return r;
    if (ctx->world_pool.slot_count() > AGES_CROWD_MAX_WORLDS) return AGES_ERR_CORRUPT_DATA;
    if (!ctx->worlds.resize(ctx->world_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;

    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        World* w = nullptr;
        if (!b.next_chunk(&chunk) || chunk.tag != kWorld || chunk.version != kChunkVersion)
            return AGES_ERR_CORRUPT_DATA;
        r = load_header(ctx, b, &w);
        if (w) ctx->worlds[ctx->world_pool.index_at(i)] = w;
        if (r != AGES_OK) return r;

        if (!b.next_chunk(&chunk) || chunk.tag != kAgents || chunk.version != kChunkVersion)
            return AGES_ERR_CORRUPT_DATA;
        r = load_agents(ctx, b, *w);
        if (r != AGES_OK) return r;

        if (!b.next_chunk(&chunk) || chunk.tag != kLanes || chunk.version != kChunkVersion)
            return AGES_ERR_CORRUPT_DATA;
        r = sim_load_lanes(*w, b);
        if (r != AGES_OK) return r;

        if (!b.next_chunk(&chunk) || chunk.tag != kDisturbances || chunk.version != kChunkVersion)
            return AGES_ERR_CORRUPT_DATA;
        r = sim_load_disturbances(*w, b);
        if (r != AGES_OK) return r;
    }
    return AGES_OK;
}

}  // namespace

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i)
        if (ctx->worlds[ctx->world_pool.index_at(i)]->phase != AGES_CROWD_PHASE_IDLE) return AGES_CROWD_ERR_PHASE;
    BlobWriter b(ctx->host, "crowd", AGES_CROWD_STATE_SCHEMA);
    b.begin_chunk(kWorldPool, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->world_pool.save(b);
    b.end_chunk();
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i)
        if (!save_world(*ctx->worlds[ctx->world_pool.index_at(i)], b)) return AGES_ERR_OUT_OF_MEMORY;
    return b.finish(out);
}

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->world_pool.size() != 0) return AGES_ERR_STATE;
    BlobReader b;
    ages_result r = b.open(blob, blob_size, "crowd");
    if (r != AGES_OK) return r;
    if (b.schema() != AGES_CROWD_STATE_SCHEMA) return AGES_ERR_VERSION;
    clear_worlds(ctx);
    r = load_chunks(ctx, b);
    if (r != AGES_OK) clear_worlds(ctx);  // leave the context valid and empty
    return r;
}

}  // namespace crowd
}  // namespace ages
