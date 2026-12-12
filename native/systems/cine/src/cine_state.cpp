// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: one CNPL chunk with the player handle pool and, per live player in
// id order, its transport state, held slots and captured initial values. Assets
// are the host's: it registers them again before the load. The blob is untrusted.
#include "cine_internal.hpp"

namespace ages {
namespace cine {
namespace {

constexpr uint32_t kChunkPlayers = AGES_FOURCC('C', 'N', 'P', 'L');
constexpr uint32_t kChunkVersion = 1;
constexpr uint32_t kMaxValues = AGES_CINE_MAX_SLOTS * AGES_CINE_MAX_COMPONENTS;

void save_player(BlobWriter& w, const Player& p)
{
    w.put(p.asset);
    w.put(p.time);
    w.put(p.move_from);
    w.put(p.user_data);
    w.put(p.rate);
    w.put(p.status);
    w.put(p.loop_mode);
    w.put(p.loops_left);
    w.put(p.loop_index);
    w.put(p.flags);
    w.put(p.finish);
    w.put(p.pending);
    w.put(p.preview);
    w.put(p.active_sections);
    const uint32_t words = p.held.size();
    const uint32_t values = p.initial.size();
    w.put(words);
    w.put(values);
    w.write(p.held.data(), uint64_t(words) * sizeof(uint64_t));
    w.write(p.restore.data(), uint64_t(words) * sizeof(uint64_t));
    w.write(p.has_initial.data(), uint64_t(words) * sizeof(uint64_t));
    w.write(p.initial.data(), uint64_t(values) * sizeof(double));
}

ages_result load_player(BlobReader& r, Player* p)
{
    uint32_t words = 0, values = 0;
#define GET(x)                                                  \
    do {                                                        \
        if (r.get(&(x)) != AGES_OK) return AGES_ERR_CORRUPT_DATA; \
    } while (0)
    GET(p->asset);
    GET(p->time);
    GET(p->move_from);
    GET(p->user_data);
    GET(p->rate);
    GET(p->status);
    GET(p->loop_mode);
    GET(p->loops_left);
    GET(p->loop_index);
    GET(p->flags);
    GET(p->finish);
    GET(p->pending);
    GET(p->preview);
    GET(p->active_sections);
    GET(words);
    GET(values);
#undef GET
    if (!finite_d(p->time) || !finite_d(p->move_from) || !finite_d(p->rate)) return AGES_ERR_CORRUPT_DATA;
    if (p->status < AGES_CINE_STATUS_STOPPED || p->status > AGES_CINE_STATUS_PAUSED ||
        p->loop_mode < AGES_CINE_LOOP_NONE || p->loop_mode > AGES_CINE_LOOP_PINGPONG ||
        p->finish < AGES_CINE_FINISH_RESTORE || p->finish > AGES_CINE_FINISH_HOLD || p->loops_left < -1)
        return AGES_ERR_CORRUPT_DATA;
    if (words > kSlotWords || values > kMaxValues) return AGES_ERR_CORRUPT_DATA;
    ages_result res = r.read_array(&p->held, words);
    if (res == AGES_OK) res = r.read_array(&p->restore, words);
    if (res == AGES_OK) res = r.read_array(&p->has_initial, words);
    if (res == AGES_OK) res = r.read_array(&p->initial, values);
    if (res != AGES_OK) return res;
    for (uint32_t i = 0; i < values; ++i)
        if (!finite_d(p->initial[i])) return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

void clear_players(ages_plugin_ctx* ctx)
{
    for (uint32_t i = 0; i < ctx->player_data.size(); ++i) destroy_player(ctx, i);
    ctx->player_data.clear();
    ctx->players.clear();
}

ages_result load_all(ages_plugin_ctx* ctx, BlobReader& r)
{
    ages_state_chunk chunk;
    bool seen = false;
    while (r.next_chunk(&chunk)) {
        if (chunk.tag != kChunkPlayers) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_VERSION;
            continue;
        }
        if (seen) return AGES_ERR_CORRUPT_DATA;
        if (chunk.version != kChunkVersion) return AGES_ERR_VERSION;
        seen = true;
        const ages_result res = ctx->players.load(r);
        if (res != AGES_OK) return res;
        if (ctx->players.size() > AGES_CINE_MAX_PLAYERS || ctx->players.slot_count() > AGES_CINE_MAX_PLAYERS)
            return AGES_ERR_CORRUPT_DATA;
        if (!ctx->player_data.resize(ctx->players.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < ctx->players.size(); ++i) {
            Player* p = ctx->host.create<Player>(ctx->host);
            if (!p) return AGES_ERR_OUT_OF_MEMORY;
            ctx->player_data[ctx->players.index_at(i)] = p;
            const ages_result one = load_player(r, p);
            if (one != AGES_OK) return one;
        }
    }
    return seen ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

}  // namespace

ages_result state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    BlobWriter w(ctx->host, "cine", AGES_CINE_STATE_SCHEMA);
    w.begin_chunk(kChunkPlayers, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->players.save(w);
    for (uint32_t i = 0; i < ctx->players.size(); ++i) save_player(w, *ctx->player_data[ctx->players.index_at(i)]);
    w.end_chunk();
    return w.finish(out);
}

ages_result state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->players.size()) return AGES_ERR_STATE;
    BlobReader r;
    ages_result res = r.open(blob, blob_size, "cine");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_CINE_STATE_SCHEMA) return AGES_ERR_VERSION;
    clear_players(ctx);
    res = load_all(ctx, r);
    if (res != AGES_OK) clear_players(ctx);  // leave the context valid and empty
    return res;
}

}  // namespace cine
}  // namespace ages
