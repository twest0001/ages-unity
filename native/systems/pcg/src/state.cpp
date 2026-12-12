// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State save and load (DESIGN.md section 11). Saved: worlds, source descriptions
// (not their content), generators, cells, published batches and pending events.
// Not saved: assets and source data (the host sets them again), the result cache,
// tasks and queries.
#include "src/internal.hpp"

namespace ages {
namespace pcg {
namespace {

constexpr uint32_t kWorlds = AGES_FOURCC('P', 'W', 'L', 'D');
constexpr uint32_t kSources = AGES_FOURCC('P', 'S', 'R', 'C');
constexpr uint32_t kGenerators = AGES_FOURCC('P', 'G', 'E', 'N');
constexpr uint32_t kGenSources = AGES_FOURCC('P', 'G', 'S', 'R');
constexpr uint32_t kBatches = AGES_FOURCC('P', 'B', 'A', 'T');
constexpr uint32_t kCells = AGES_FOURCC('P', 'C', 'E', 'L');
constexpr uint32_t kEvents = AGES_FOURCC('P', 'E', 'V', 'T');
constexpr uint32_t kMaxText = 1u << 20;

#define PCG_TRY(expr)                    \
    do {                                 \
        const ages_result r_ = (expr);   \
        if (r_ < 0) return r_;           \
    } while (0)
#define PCG_CHECK(cond)                             \
    do {                                            \
        if (!(cond)) return AGES_ERR_CORRUPT_DATA;  \
    } while (0)

World* world_at(const ages_plugin_ctx* ctx, uint32_t i) { return ctx->worlds[ctx->world_pool.index_at(i)]; }

// ---- save ---------------------------------------------------------------------
template <class T>
void put_array(BlobWriter& out, const ages::Array<T>& a)
{
    out.put(a.size());
    out.write(a.data(), uint64_t(a.size()) * sizeof(T));
}

void save_strings(BlobWriter& out, const StringTable& t)
{
    out.put(t.size());
    for (uint32_t i = 0; i < t.size(); ++i) {
        const uint32_t length = uint32_t(strlen(t.text_at(i)));
        out.put(length);
        out.write(t.text_at(i), length);
    }
}

void save_worlds(const ages_plugin_ctx* ctx, BlobWriter& out)
{
    save_strings(out, ctx->names);
    ctx->world_pool.save(out);
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        const World* w = world_at(ctx, i);
        out.put(w->handle);
        out.put(w->desc.user);
        out.put(w->desc.seed_quantum);
        out.put(w->desc.cache_budget_bytes);
        out.put(w->desc.generator_capacity);
        out.put(w->desc.source_capacity);
        out.put(w->desc.flags);
        out.put(w->next_query);
        save_strings(out, w->strings);
    }
}

void save_sources(const ages_plugin_ctx* ctx, BlobWriter& out)
{
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        const World* w = world_at(ctx, i);
        out.put(w->sources.size());
        for (const Source* s : w->sources) {
            out.put(s->id);
            out.put(s->revision);
            out.put(s->kind);
            out.put(s->tags);
            out.put(s->transform);
            out.put(s->bounds);
            out.put(s->tile_cols);
            out.put(s->tile_rows);
            out.put(s->layout);
            out.put(s->height_min);
            out.put(s->height_max);
            put_array(out, s->tiles);
        }
    }
}

void save_generators(const ages_plugin_ctx* ctx, BlobWriter& out)
{
    ctx->gen_pool.save(out);
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        const World* w = world_at(ctx, i);
        out.put(w->generators.size());
        for (const Generator* g : w->generators) {
            out.put(g->handle);
            out.put(g->desc.graph_asset_id);
            out.put(g->desc.user);
            out.put(g->desc.transform);
            out.put(g->desc.half_extents);
            out.put(g->desc.seed);
            out.put(g->desc.flags);
            out.put(g->desc.default_grid_m);
            out.put(g->desc.generation_radius_scale);
            out.put(g->desc.cleanup_radius_scale);
            put_array(out, g->params);
            put_array(out, g->param_bytes);
            out.put(g->full_request);
            out.put(g->had_work);
            out.put(g->error_count);
            put_array(out, g->inspect_nodes);
        }
    }
}

void save_batches(const ages_plugin_ctx* ctx, BlobWriter& out)
{
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        const World* w = world_at(ctx, i);
        out.put(w->batches.size());
        for (const BatchRec* b : w->batches) {
            const SpawnBlock* s = b->block;
            out.put(b->id);
            out.put(b->generator);
            out.put(b->cell);
            out.put(b->node_index);
            out.put(b->content_hash);
            out.put(s->entry_index);
            out.put(s->sub_index);
            out.put(s->flags);
            out.put(s->asset_id);
            out.put(s->kind);
            out.put(s->custom_float_count);
            out.put(s->bounds);
            put_array(out, s->transforms);
            put_array(out, s->custom);
            put_array(out, s->seeds);
        }
    }
}

void save_cells(const ages_plugin_ctx* ctx, BlobWriter& out)
{
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        const World* w = world_at(ctx, i);
        for (const Generator* g : w->generators) {
            out.put(g->cells.size());
            for (const Cell* c : g->cells) {
                // A cell in flight goes back to the queue.
                const CellState state = c->state == CellState::Running ? CellState::Queued : c->state;
                out.put(c->key);
                out.put(uint8_t(state));
                out.put(c->dirty);
                out.put(c->bypass_cache);
                out.put(c->has_output);
                out.put(c->export_hash);
                out.put(c->batches.size());
                for (const BatchRec* b : c->batches) out.put(b->id);
            }
        }
    }
}

// ---- load ---------------------------------------------------------------------
// Skip to the next chunk with this tag. Unknown optional chunks are ignored.
ages_result open_chunk(BlobReader& in, uint32_t tag)
{
    ages_state_chunk chunk;
    while (in.next_chunk(&chunk)) {
        if (chunk.tag == tag) return chunk.version == 1 ? AGES_OK : AGES_ERR_VERSION;
        PCG_CHECK(!(chunk.flags & AGES_CHUNK_REQUIRED));
    }
    return AGES_ERR_CORRUPT_DATA;
}

// A count followed by at least `min_bytes` per element.
ages_result get_count(BlobReader& in, uint64_t min_bytes, uint32_t* out)
{
    PCG_TRY(in.get(out));
    PCG_CHECK(uint64_t(*out) * min_bytes <= in.remaining());
    return AGES_OK;
}

template <class T>
ages_result get_array(BlobReader& in, ages::Array<T>* out)
{
    uint32_t n = 0;
    PCG_TRY(get_count(in, sizeof(T), &n));
    return in.read_array(out, n);
}

ages_result load_strings(ages::Host host, BlobReader& in, StringTable* t)
{
    uint32_t count = 0;
    PCG_TRY(get_count(in, 4, &count));
    ages::Array<char> text(host);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t length = 0;
        PCG_TRY(in.get(&length));
        PCG_CHECK(length <= kMaxText && length <= in.remaining());
        if (!text.resize(length + 1)) return AGES_ERR_OUT_OF_MEMORY;
        PCG_TRY(in.read(text.data(), length));
        text[length] = 0;
        t->intern(text.data(), length);
    }
    return AGES_OK;
}

ages_result load_worlds(ages_plugin_ctx* ctx, BlobReader& in)
{
    PCG_TRY(load_strings(ctx->host, in, &ctx->names));
    PCG_TRY(ctx->world_pool.load(in));
    if (!ctx->worlds.resize(ctx->world_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        ages_pcg_world_desc desc = {};
        desc.size = sizeof desc;
        desc.version = AGES_PCG_WORLD_DESC_VERSION;
        uint64_t handle = 0, next_query = 0;
        PCG_TRY(in.get(&handle));
        PCG_CHECK(handle == ctx->world_pool.id_at(i));
        PCG_TRY(in.get(&desc.user));
        PCG_TRY(in.get(&desc.seed_quantum));
        PCG_TRY(in.get(&desc.cache_budget_bytes));
        PCG_TRY(in.get(&desc.generator_capacity));
        PCG_TRY(in.get(&desc.source_capacity));
        PCG_TRY(in.get(&desc.flags));
        PCG_TRY(in.get(&next_query));
        PCG_CHECK(desc.seed_quantum >= 0 && __builtin_isfinite(desc.seed_quantum));
        World* w = world_new(ctx, desc);
        if (!w) return AGES_ERR_OUT_OF_MEMORY;
        w->handle = handle;
        w->next_query = next_query;
        ctx->worlds[HandlePool::index(handle)] = w;
        PCG_TRY(load_strings(ctx->host, in, &w->strings));
    }
    return AGES_OK;
}

ages_result load_sources(ages_plugin_ctx* ctx, BlobReader& in)
{
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        World* w = world_at(ctx, i);
        uint32_t count = 0;
        PCG_TRY(get_count(in, 64, &count));
        PCG_CHECK(count <= AGES_PCG_MAX_SOURCES);
        uint64_t previous = 0;
        for (uint32_t j = 0; j < count; ++j) {
            Source* s = w->host.create<Source>(w->host);
            if (!s || !w->sources.push(s)) {
                w->host.destroy(s);
                return AGES_ERR_OUT_OF_MEMORY;
            }
            PCG_TRY(in.get(&s->id));
            PCG_TRY(in.get(&s->revision));
            PCG_TRY(in.get(&s->kind));
            PCG_TRY(in.get(&s->tags));
            PCG_TRY(in.get(&s->transform));
            PCG_TRY(in.get(&s->bounds));
            PCG_TRY(in.get(&s->tile_cols));
            PCG_TRY(in.get(&s->tile_rows));
            PCG_TRY(in.get(&s->layout));
            PCG_TRY(in.get(&s->height_min));
            PCG_TRY(in.get(&s->height_max));
            PCG_TRY(get_array(in, &s->tiles));
            PCG_CHECK(s->id > previous && s->kind >= AGES_PCG_SOURCE_HEIGHTFIELD && s->kind <= AGES_PCG_SOURCE_PARAMS &&
                      s->tags.count <= kMaxDataTags && finite_transform(s->transform) &&
                      uint64_t(s->tile_cols) * s->tile_rows == s->tiles.size());
            previous = s->id;
        }
    }
    return AGES_OK;
}

ages_result load_generators(ages_plugin_ctx* ctx, BlobReader& in)
{
    PCG_TRY(ctx->gen_pool.load(in));
    if (!ctx->generators.resize(ctx->gen_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t total = 0;
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        World* w = world_at(ctx, i);
        uint32_t count = 0;
        PCG_TRY(get_count(in, 128, &count));
        PCG_CHECK(count <= AGES_PCG_MAX_GENERATORS);
        uint32_t previous = 0;
        for (uint32_t j = 0; j < count; ++j) {
            uint64_t handle = 0;
            PCG_TRY(in.get(&handle));
            PCG_CHECK(ctx->gen_pool.valid(handle));
            const uint32_t index = HandlePool::index(handle);
            PCG_CHECK(!ctx->generators[index] && (j == 0 || index > previous));
            previous = index;
            Generator* g = w->host.create<Generator>(w->host);
            if (!g || !w->generators.push(g)) {
                w->host.destroy(g);
                return AGES_ERR_OUT_OF_MEMORY;
            }
            g->handle = handle;
            g->world = w;
            ctx->generators[index] = g;
            ++total;
            ages_pcg_generator_desc& d = g->desc;
            d.size = sizeof d;
            d.version = AGES_PCG_GENERATOR_DESC_VERSION;
            PCG_TRY(in.get(&d.graph_asset_id));
            PCG_TRY(in.get(&d.user));
            PCG_TRY(in.get(&d.transform));
            PCG_TRY(in.get(&d.half_extents));
            PCG_TRY(in.get(&d.seed));
            PCG_TRY(in.get(&d.flags));
            PCG_TRY(in.get(&d.default_grid_m));
            PCG_TRY(in.get(&d.generation_radius_scale));
            PCG_TRY(in.get(&d.cleanup_radius_scale));
            PCG_CHECK(finite_transform(d.transform) && finite3(d.half_extents) && d.half_extents.x >= 0 &&
                      d.half_extents.y >= 0 && d.half_extents.z >= 0 &&
                      (!d.default_grid_m || (d.default_grid_m >= 4 && d.default_grid_m <= 4194304 &&
                                             !(d.default_grid_m & (d.default_grid_m - 1)))) &&
                      d.generation_radius_scale >= 0 && d.cleanup_radius_scale >= 0);
            PCG_TRY(get_array(in, &g->params));
            PCG_TRY(get_array(in, &g->param_bytes));
            for (const ParamStore& p : g->params)
                PCG_CHECK(p.size && p.size == attr_size(p.type) && !(p.at & 7u) &&
                          uint64_t(p.at) + p.size <= g->param_bytes.size());
            PCG_TRY(in.get(&g->full_request));
            PCG_TRY(in.get(&g->had_work));
            PCG_TRY(in.get(&g->error_count));
            PCG_TRY(get_array(in, &g->inspect_nodes));
            g->started_ns = w->host.api()->time_ns(w->host.api()->user);
        }
    }
    PCG_CHECK(total == ctx->gen_pool.size());
    return AGES_OK;
}

ages_result load_gen_sources(ages_plugin_ctx* ctx, BlobReader& in)
{
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        World* w = world_at(ctx, i);
        PCG_TRY(get_array(in, &w->gen_sources));
        for (const ages_pcg_gen_source& s : w->gen_sources)
            PCG_CHECK(finite3(s.position) && finite3(widen(s.direction)) && __builtin_isfinite(s.radius_scale));
    }
    return AGES_OK;
}

ages_result load_batches(ages_plugin_ctx* ctx, BlobReader& in)
{
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        World* w = world_at(ctx, i);
        uint32_t count = 0;
        PCG_TRY(get_count(in, 128, &count));
        uint64_t previous = 0;
        for (uint32_t j = 0; j < count; ++j) {
            BatchRec* b = w->host.create<BatchRec>();
            SpawnBlock* s = w->host.create<SpawnBlock>(w->host);
            if (!b || !s || !w->batches.push(b)) {
                w->host.destroy(b);
                w->host.destroy(s);
                return AGES_ERR_OUT_OF_MEMORY;
            }
            *b = BatchRec{};
            b->block = s;
            PCG_TRY(in.get(&b->id));
            PCG_TRY(in.get(&b->generator));
            PCG_TRY(in.get(&b->cell));
            PCG_TRY(in.get(&b->node_index));
            PCG_TRY(in.get(&b->content_hash));
            PCG_TRY(in.get(&s->entry_index));
            PCG_TRY(in.get(&s->sub_index));
            PCG_TRY(in.get(&s->flags));
            PCG_TRY(in.get(&s->asset_id));
            PCG_TRY(in.get(&s->kind));
            PCG_TRY(in.get(&s->custom_float_count));
            PCG_TRY(in.get(&s->bounds));
            PCG_TRY(get_array(in, &s->transforms));
            PCG_TRY(get_array(in, &s->custom));
            PCG_TRY(get_array(in, &s->seeds));
            PCG_CHECK(b->id > previous && s->custom_float_count <= AGES_PCG_MAX_CUSTOM_FLOATS &&
                      uint64_t(s->custom.size()) == uint64_t(s->count()) * s->custom_float_count &&
                      (!s->seeds.size() || s->seeds.size() == s->count()));
            previous = b->id;
        }
    }
    return AGES_OK;
}

ages_result load_cells(ages_plugin_ctx* ctx, BlobReader& in)
{
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        World* w = world_at(ctx, i);
        // Every batch belongs to exactly one cell.
        ages::Array<uint8_t> claimed(w->host);
        if (!claimed.resize(w->batches.size())) return AGES_ERR_OUT_OF_MEMORY;
        uint32_t used = 0;
        for (Generator* g : w->generators) {
            uint32_t count = 0;
            PCG_TRY(get_count(in, 24, &count));
            for (uint32_t j = 0; j < count; ++j) {
                Cell* c = w->host.create<Cell>(w->host);
                if (!c || !g->cells.push(c)) {
                    w->host.destroy(c);
                    return AGES_ERR_OUT_OF_MEMORY;
                }
                uint8_t state = 0;
                uint32_t batches = 0;
                PCG_TRY(in.get(&c->key));
                PCG_TRY(in.get(&state));
                PCG_TRY(in.get(&c->dirty));
                PCG_TRY(in.get(&c->bypass_cache));
                PCG_TRY(in.get(&c->has_output));
                PCG_TRY(in.get(&c->export_hash));
                PCG_TRY(get_count(in, 8, &batches));
                PCG_CHECK(state <= uint8_t(CellState::Generated) && state != uint8_t(CellState::Running));
                PCG_CHECK(j == 0 || key_less(g->cells[j - 1]->key, c->key));
                c->state = CellState(state);
                // The node code may have changed: generated cells are out of date.
                c->stale = c->state == CellState::Generated;
                for (uint32_t k = 0; k < batches; ++k) {
                    uint64_t id = 0;
                    PCG_TRY(in.get(&id));
                    uint32_t at = 0;
                    BatchRec* b = find_batch(w, id, &at);
                    PCG_CHECK(b && !claimed[at] && b->generator == g->handle && !key_less(b->cell, c->key) &&
                              !key_less(c->key, b->cell));
                    claimed[at] = 1;
                    ++used;
                    if (!c->batches.push(b)) return AGES_ERR_OUT_OF_MEMORY;
                }
            }
        }
        PCG_CHECK(used == w->batches.size());
    }
    return AGES_OK;
}

ages_result load_all(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    BlobReader in;
    PCG_TRY(in.open(blob, size, kSystem));
    if (in.schema() != AGES_PCG_STATE_SCHEMA) return AGES_ERR_VERSION;
    PCG_TRY(open_chunk(in, kWorlds));
    PCG_TRY(load_worlds(ctx, in));
    PCG_TRY(open_chunk(in, kSources));
    PCG_TRY(load_sources(ctx, in));
    PCG_TRY(open_chunk(in, kGenerators));
    PCG_TRY(load_generators(ctx, in));
    PCG_TRY(open_chunk(in, kGenSources));
    PCG_TRY(load_gen_sources(ctx, in));
    PCG_TRY(open_chunk(in, kBatches));
    PCG_TRY(load_batches(ctx, in));
    PCG_TRY(open_chunk(in, kCells));
    PCG_TRY(load_cells(ctx, in));
    PCG_TRY(open_chunk(in, kEvents));
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) PCG_TRY(get_array(in, &world_at(ctx, i)->events));
    ages_state_chunk extra;
    while (in.next_chunk(&extra)) PCG_CHECK(!(extra.flags & AGES_CHUNK_REQUIRED));
    return AGES_OK;
}

}  // namespace

void state_clear(ages_plugin_ctx* ctx)
{
    for (World*& w : ctx->worlds) {
        if (w) world_free(ctx, w);
        w = nullptr;
    }
    ctx->worlds.clear();
    ctx->world_pool.clear();
    ctx->generators.clear();
    ctx->gen_pool.clear();
    ctx->names.clear();
}

ages_result state_save(ages_plugin_ctx* ctx, const ages_writer* writer)
{
    if (!ctx || !writer || !writer->write) return AGES_ERR_INVALID_ARG;
    BlobWriter out(ctx->host, kSystem, AGES_PCG_STATE_SCHEMA);
    struct Chunk {
        uint32_t tag;
        void (*save)(const ages_plugin_ctx*, BlobWriter&);
    };
    static const Chunk chunks[] = {
        {kWorlds, save_worlds},
        {kSources, save_sources},
        {kGenerators, save_generators},
        {kGenSources,
         [](const ages_plugin_ctx* c, BlobWriter& w) {
             for (uint32_t i = 0; i < c->world_pool.size(); ++i) put_array(w, world_at(c, i)->gen_sources);
         }},
        {kBatches, save_batches},
        {kCells, save_cells},
        {kEvents,
         [](const ages_plugin_ctx* c, BlobWriter& w) {
             for (uint32_t i = 0; i < c->world_pool.size(); ++i) put_array(w, world_at(c, i)->events);
         }},
    };
    for (const Chunk& chunk : chunks) {
        out.begin_chunk(chunk.tag, 1, AGES_CHUNK_REQUIRED);
        chunk.save(ctx, out);
        out.end_chunk();
    }
    return out.finish(writer);
}

ages_result state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    state_clear(ctx);
    const ages_result r = load_all(ctx, blob, size);
    if (r < 0) {
        state_clear(ctx);
        ctx->host.logf(AGES_LOG_ERROR, kSystem, "state load failed (%d)", r);
    }
    return r;
}

}  // namespace pcg
}  // namespace ages
