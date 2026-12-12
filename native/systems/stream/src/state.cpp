// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Hot-swap and save-game state (DESIGN.md §8), and the debug snapshot.
//
// Chunks, all version 1. SHDL once, then per world, in handle order:
//   SHDL  world handle pool
//   SWLD  WorldRecord
//   SCEL  u32 count, u32 0, CellRecord[count]    cells that differ from a new world
//   SLYR  u32 count, u32 0, LayerRecord[count]
//   SPRX  u32 count, u32 0, ProxyRecord[count]   proxies that differ from a new world
//   SSRC  u32 count, u32 0, HistoryRecord[count]
// Cells carry the last query's results too, so that a frame that skips the query
// behaves the same before and after a swap.
#include <math.h>

#include "src/context.hpp"

namespace ages {
namespace stream {
namespace {

constexpr const char* kSystem = "stream";
constexpr uint32_t kHandles = AGES_FOURCC('S', 'H', 'D', 'L');
constexpr uint32_t kWorld = AGES_FOURCC('S', 'W', 'L', 'D');
constexpr uint32_t kCells = AGES_FOURCC('S', 'C', 'E', 'L');
constexpr uint32_t kLayers = AGES_FOURCC('S', 'L', 'Y', 'R');
constexpr uint32_t kProxies = AGES_FOURCC('S', 'P', 'R', 'X');
constexpr uint32_t kSources = AGES_FOURCC('S', 'S', 'R', 'C');

struct WorldRecord {
    uint64_t id, asset_id, layout_hash, frame, query_hash;
    uint32_t has_query_hash, layer_epoch, config_epoch, layers_dirty;
    ages_stream_config config;
};
static_assert(sizeof(WorldRecord) == 136, "SWLD");

struct CellRecord {
    uint64_t key;
    uint32_t state_frame, retry_frame, issued_frame;
    float spatial, dist_sq, slow_ratio, block_ratio;
    int8_t current, wanted;
    uint8_t pending, flags, source_priority, blocking;
    int8_t range, keep;
    uint32_t pad;
};
static_assert(sizeof(CellRecord) == 48, "SCEL");

struct LayerRecord {
    uint32_t name_id;
    int8_t requested, effective;
    uint16_t pad;
};
static_assert(sizeof(LayerRecord) == 8, "SLYR");

struct ProxyRecord {
    uint64_t source_key, host_key;
    uint32_t index, proxy_layer, calls_until_ready, last_requested_frame;
    uint8_t state, retry;
    uint16_t pad;
    uint32_t pad2;
};
static_assert(sizeof(ProxyRecord) == 40, "SPRX");

struct HistoryRecord {
    uint64_t id;
    double last_time;
    ages_vec3 last_position, average, location;
    ages_quat rotation;
    uint32_t seen;
};
static_assert(sizeof(HistoryRecord) == 72, "SSRC");

bool cell_is_default(const CellState& s, const CellQuery& q)
{
    const CellSourceInfo& i = q.info;
    return s.current == 0 && s.wanted == 0 && s.pending == 0 && s.flags == 0 && s.state_frame == 0 &&
           s.retry_frame == 0 && s.issued_frame == 0 && q.range == 0 && q.keep == 0 && i.spatial == kNoValue &&
           i.dist_sq == kNoValue && i.slow_ratio == kNoValue && i.block_ratio == kNoValue &&
           i.source_priority == 255 && i.blocking == 0;
}

bool proxy_is_default(const ProxyState& p)
{
    const WarmupState fresh;
    return p.state == kProxyHidden && p.retry == 0 && p.warm.calls_until_ready == fresh.calls_until_ready &&
           p.warm.last_requested_frame == fresh.last_requested_frame;
}

void begin_list(BlobWriter& out, uint32_t tag, uint32_t count, uint32_t flags = 0)
{
    out.begin_chunk(tag, 1, flags);
    out.put(count);
    out.put(uint32_t(0));
}

void save_world(BlobWriter& out, const World& w)
{
    const Layout& l = *w.layout;

    WorldRecord head = {};
    head.id = w.id;
    head.asset_id = l.asset_id;
    head.layout_hash = l.hash;
    head.frame = w.frame;
    head.query_hash = w.query_hash;
    head.has_query_hash = w.has_query_hash;
    head.layer_epoch = w.layer_epoch;
    head.config_epoch = w.config_epoch;
    head.layers_dirty = w.layers_dirty;
    head.config = w.config;
    out.begin_chunk(kWorld, 1, AGES_CHUNK_REQUIRED);
    out.put(head);
    out.end_chunk();

    uint32_t count = 0;
    for (uint32_t c = 0; c < w.cells.size(); ++c) count += !cell_is_default(w.cells[c], w.query[c]);
    begin_list(out, kCells, count, AGES_CHUNK_REQUIRED);
    for (uint32_t c = 0; c < w.cells.size(); ++c) {
        const CellState& s = w.cells[c];
        const CellQuery& q = w.query[c];
        if (cell_is_default(s, q)) continue;
        CellRecord r = {};
        r.key = l.cells[c].key;
        r.state_frame = s.state_frame;
        r.retry_frame = s.retry_frame;
        r.issued_frame = s.issued_frame;
        r.spatial = q.info.spatial;
        r.dist_sq = q.info.dist_sq;
        r.slow_ratio = q.info.slow_ratio;
        r.block_ratio = q.info.block_ratio;
        r.current = s.current;
        r.wanted = s.wanted;
        r.pending = s.pending;
        r.flags = s.flags;
        r.source_priority = q.info.source_priority;
        r.blocking = q.info.blocking;
        r.range = q.range;
        r.keep = q.keep;
        out.put(r);
    }
    out.end_chunk();

    begin_list(out, kLayers, w.layer_requested.size());
    for (uint32_t i = 0; i < w.layer_requested.size(); ++i)
        out.put(LayerRecord{l.layers[i].name_id, w.layer_requested[i], w.layer_effective[i], 0});
    out.end_chunk();

    count = 0;
    for (const ProxyState& p : w.proxies) count += !proxy_is_default(p);
    begin_list(out, kProxies, count);
    for (uint32_t i = 0; i < w.proxies.size(); ++i) {
        const ProxyState& p = w.proxies[i];
        if (proxy_is_default(p)) continue;
        const ages_stream_proxy_desc& d = l.proxies[i];
        ProxyRecord r = {};
        r.source_key = l.cells[d.source_cell].key;
        r.host_key = l.cells[d.proxy_cell].key;
        r.index = i;
        r.proxy_layer = d.proxy_layer;
        r.calls_until_ready = p.warm.calls_until_ready;
        r.last_requested_frame = p.warm.last_requested_frame;
        r.state = p.state;
        r.retry = p.retry;
        out.put(r);
    }
    out.end_chunk();

    begin_list(out, kSources, w.history.size());
    for (const SourceRecord& s : w.history) {
        HistoryRecord r = {};
        r.id = s.id;
        r.last_time = s.velocity.last_time;
        r.last_position = s.velocity.last_position;
        r.average = s.velocity.average;
        r.location = s.quantized.location;
        r.rotation = s.quantized.rotation;
        r.seen = s.velocity.seen;
        out.put(r);
    }
    out.end_chunk();
}

template <class T>
ages_result read_list(BlobReader& in, Array<T>* out, uint32_t max)
{
    uint32_t count = 0, pad = 0;
    if (in.get(&count) < 0 || in.get(&pad) < 0 || count > max) return AGES_ERR_CORRUPT_DATA;
    return in.read_array(out, count);
}

bool finite3(ages_vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }
bool state_ok(int8_t s) { return s >= AGES_STREAM_UNLOADED && s <= AGES_STREAM_ACTIVATED; }

ages_result load_world(ages_plugin_ctx* ctx, BlobReader& in, World** out)
{
    WorldRecord head;
    if (in.get(&head) < 0) return AGES_ERR_CORRUPT_DATA;
    if (!ctx->pool.valid(head.id)) return AGES_ERR_CORRUPT_DATA;
    const uint32_t slot = HandlePool::index(head.id);
    if (slot >= kMaxWorlds || ctx->worlds[slot] || check_config(&head.config) < 0) return AGES_ERR_CORRUPT_DATA;
    Layout* layout = find_layout(ctx, head.asset_id);
    if (!layout || !ctx->space_ok) {
        ctx->host.logf(AGES_LOG_ERROR, kSystem, "state_load: layout %llu is not registered",
                       static_cast<unsigned long long>(head.asset_id));
        return AGES_ERR_NOT_FOUND;
    }
    World* w = new_world(ctx, slot, head.id, layout);
    if (!w) return AGES_ERR_OUT_OF_MEMORY;
    w->config = head.config;
    w->config.size = sizeof(ages_stream_config);
    w->frame = head.frame;
    w->query_hash = head.query_hash;
    w->has_query_hash = head.has_query_hash != 0 && head.layout_hash == layout->hash;
    w->layer_epoch = head.layer_epoch;
    w->config_epoch = head.config_epoch;
    w->layers_dirty = head.layers_dirty != 0;
    *out = w;
    return AGES_OK;
}

// Cells are matched by key, which is also right when the layout was re-cooked
// between the save and the load: cells that are gone are dropped.
ages_result load_cells(ages_plugin_ctx* ctx, BlobReader& in, World* w)
{
    Array<CellRecord> records(ctx->host, AGES_MEM_TEMP);
    const ages_result read = read_list(in, &records, kMaxCells);
    if (read < 0) return read;
    BitSet seen;
    if (!seen.init(ctx->host, w->cells.size())) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t dropped = 0;
    for (const CellRecord& r : records) {
        if (!state_ok(r.current) || !state_ok(r.wanted) || !state_ok(r.range) || !state_ok(r.keep) ||
            r.pending > AGES_STREAM_OP_UNLOAD || (r.flags & ~(kCellFailed | kCellBlocking)) != 0 || r.blocking > 1 ||
            isnan(r.spatial) || isnan(r.dist_sq) || isnan(r.slow_ratio) || isnan(r.block_ratio))
            return AGES_ERR_CORRUPT_DATA;
        uint32_t c = 0;
        if (!w->layout->key_to_cell.find(r.key, &c)) {
            ++dropped;
            continue;
        }
        if (seen.test(c)) return AGES_ERR_CORRUPT_DATA;
        seen.set(c);
        w->cells[c] = CellState{r.current, r.wanted, r.pending, r.flags, r.state_frame, r.retry_frame, r.issued_frame};
        CellQuery& q = w->query[c];
        q.info.spatial = r.spatial;
        q.info.dist_sq = r.dist_sq;
        q.info.slow_ratio = r.slow_ratio;
        q.info.block_ratio = r.block_ratio;
        q.info.source_priority = r.source_priority;
        q.info.blocking = r.blocking;
        q.range = r.range;
        q.keep = r.keep;
    }
    if (dropped)
        ctx->host.logf(AGES_LOG_WARN, kSystem, "state_load: %u cells are not in the new layout", dropped);
    return AGES_OK;
}

ages_result load_layers(ages_plugin_ctx* ctx, BlobReader& in, World* w, bool same_layout)
{
    Array<LayerRecord> records(ctx->host, AGES_MEM_TEMP);
    const ages_result read = read_list(in, &records, kMaxLayers);
    if (read < 0) return read;
    const Layout& l = *w->layout;
    if (same_layout && records.size() != w->layer_requested.size()) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < records.size(); ++i) {
        const LayerRecord& r = records[i];
        if (!state_ok(r.requested) || !state_ok(r.effective)) return AGES_ERR_CORRUPT_DATA;
        uint32_t at = i;
        if (!same_layout) {
            at = 0;
            while (at < l.layers.size() && l.layers[at].name_id != r.name_id) ++at;
            if (at == l.layers.size()) continue;
        }
        w->layer_requested[at] = r.requested;
        w->layer_effective[at] = r.effective;
    }
    if (!same_layout) w->layers_dirty = true;
    return AGES_OK;
}

// The proxy of the new layout that matches a record, or UINT32_MAX.
uint32_t match_proxy(const World& w, const ProxyRecord& r)
{
    const Layout& l = *w.layout;
    uint32_t source = 0;
    if (!l.key_to_cell.find(r.source_key, &source)) return UINT32_MAX;
    for (uint32_t i = l.by_source.first[source]; i < l.by_source.first[source + 1]; ++i) {
        const uint32_t p = l.by_source.items[i];
        if (l.proxies[p].proxy_layer == r.proxy_layer && l.cells[l.proxies[p].proxy_cell].key == r.host_key) return p;
    }
    return UINT32_MAX;
}

ages_result load_proxies(ages_plugin_ctx* ctx, BlobReader& in, World* w, bool same_layout)
{
    Array<ProxyRecord> records(ctx->host, AGES_MEM_TEMP);
    const ages_result read = read_list(in, &records, kMaxProxies);
    if (read < 0) return read;
    for (const ProxyRecord& r : records) {
        if (r.state > kProxyShown || r.retry > 1) return AGES_ERR_CORRUPT_DATA;
        uint32_t p = r.index;
        if (!same_layout) p = match_proxy(*w, r);
        else if (p >= w->proxies.size()) return AGES_ERR_CORRUPT_DATA;
        if (p >= w->proxies.size()) continue;
        w->proxies[p] = ProxyState{r.state, r.retry, WarmupState{r.calls_until_ready, r.last_requested_frame}};
    }
    return AGES_OK;
}

ages_result load_history(ages_plugin_ctx* ctx, BlobReader& in, World* w)
{
    Array<HistoryRecord> records(ctx->host, AGES_MEM_TEMP);
    const ages_result read = read_list(in, &records, kMaxHistory);
    if (read < 0) return read;
    w->history.clear();
    for (const HistoryRecord& r : records) {
        const ages_quat& q = r.rotation;
        if (!isfinite(r.last_time) || !finite3(r.last_position) || !finite3(r.average) || !finite3(r.location) ||
            !isfinite(q.x) || !isfinite(q.y) || !isfinite(q.z) || !isfinite(q.w))
            return AGES_ERR_CORRUPT_DATA;
        SourceRecord s = {};
        s.id = r.id;
        s.velocity.last_position = r.last_position;
        s.velocity.average = r.average;
        s.velocity.last_time = r.last_time;
        s.velocity.seen = r.seen;
        s.quantized.location = r.location;
        s.quantized.rotation = r.rotation;
        if (!w->history.push(s)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result load_chunks(ages_plugin_ctx* ctx, const void* blob, uint64_t size)
{
    BlobReader in;
    ages_result r = in.open(blob, size, kSystem);
    if (r < 0) return r;
    if (in.schema() != AGES_STREAM_STATE_SCHEMA) return AGES_ERR_VERSION;

    ages_state_chunk chunk;
    if (!in.next_chunk(&chunk) || chunk.tag != kHandles) return AGES_ERR_CORRUPT_DATA;
    if (chunk.version != 1) return AGES_ERR_VERSION;
    r = ctx->pool.load(in);
    if (r < 0) return r;

    World* w = nullptr;  // the world of the last SWLD
    uint32_t seen = 0;   // its chunks so far
    bool same_layout = false;
    uint32_t loaded = 0;
    while (in.next_chunk(&chunk)) {
        const uint32_t bit = chunk.tag == kCells     ? 1u
                             : chunk.tag == kLayers  ? 2u
                             : chunk.tag == kProxies ? 4u
                             : chunk.tag == kSources ? 8u
                                                     : 0u;
        if (chunk.tag != kWorld && bit == 0) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_CORRUPT_DATA;
            continue;
        }
        if (chunk.version != 1) return AGES_ERR_VERSION;
        if (chunk.tag == kWorld) {
            if (w && !(seen & 1u)) return AGES_ERR_CORRUPT_DATA;
            // The saved hash is needed to decide how the rest is matched.
            BlobReader peek = in;
            WorldRecord head;
            if (peek.get(&head) < 0) return AGES_ERR_CORRUPT_DATA;
            r = load_world(ctx, in, &w);
            if (r < 0) return r;
            same_layout = head.layout_hash == w->layout->hash;
            seen = 0;
            ++loaded;
            continue;
        }
        if (!w || (seen & bit)) return AGES_ERR_CORRUPT_DATA;
        seen |= bit;
        if (chunk.tag == kCells) r = load_cells(ctx, in, w);
        else if (chunk.tag == kLayers) r = load_layers(ctx, in, w, same_layout);
        else if (chunk.tag == kProxies) r = load_proxies(ctx, in, w, same_layout);
        else r = load_history(ctx, in, w);
        if (r < 0) return r;
    }
    if ((w && !(seen & 1u)) || loaded != ctx->pool.size()) return AGES_ERR_CORRUPT_DATA;

    for (World* world : ctx->worlds) {
        if (!world) continue;
        world->rebuild_derived();
        if (world->layers_dirty) world->resolve_layers();
    }
    return AGES_OK;
}

}  // namespace

ages_result state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    for (uint32_t i = 0; i < ctx->pool.size(); ++i)
        if (ctx->worlds[ctx->pool.index_at(i)]->in_update) return AGES_ERR_STATE;
    BlobWriter blob(ctx->host, kSystem, AGES_STREAM_STATE_SCHEMA);
    blob.begin_chunk(kHandles, 1, AGES_CHUNK_REQUIRED);
    ctx->pool.save(blob);
    blob.end_chunk();
    for (uint32_t i = 0; i < ctx->pool.size(); ++i) save_world(blob, *ctx->worlds[ctx->pool.index_at(i)]);
    return blob.finish(out);
}

ages_result state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    clear_worlds(ctx);
    const ages_result r = load_chunks(ctx, blob, blob_size);
    if (r < 0) clear_worlds(ctx);
    return r;
}

ages_result debug_snapshot(const World& w, const ages_writer* out)
{
    BlobWriter blob(w.host, kSystem, AGES_STREAM_STATE_SCHEMA);

    blob.begin_chunk(AGES_FOURCC('D', 'C', 'E', 'L'), 1);
    for (uint32_t c = 0; c < w.cells.size(); ++c) {
        ages_stream_cell_runtime cell;
        world_read_cell(w, c, &cell);
        blob.put(cell);
    }
    blob.end_chunk();

    blob.begin_chunk(AGES_FOURCC('D', 'S', 'R', 'C'), 1);
    for (uint32_t i = 0; i < w.sources.size(); ++i) {
        blob.put(w.sources[i]);
        blob.put(w.velocities[i]);
        blob.put(uint32_t(0));
    }
    blob.end_chunk();

    blob.begin_chunk(AGES_FOURCC('D', 'Q', 'R', 'Y'), 1);
    blob.put(uint32_t(w.candidates.size()));
    blob.put(uint32_t(!w.querying));
    blob.put(w.query_hash);
    blob.end_chunk();

    blob.begin_chunk(AGES_FOURCC('D', 'R', 'E', 'S'), 1);
    blob.put(w.last_result);
    blob.end_chunk();

    return blob.finish(out);
}

}  // namespace stream
}  // namespace ages
