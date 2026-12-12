// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Track A: atlas pools, page ranges, residency and streaming (DESIGN sections 4,
// 5 and 7). The CPU mirror of the page buffer is also the record of what is
// published: an entry whose source mip equals its own mip is a resident tile, a
// coarser source mip is a fallback.
//
// C's duties: World arrays are init()ed with the host, pool_ids is an ordered
// HandlePool with max_slots = AGES_VOLUME_MAX_POOLS.
#include "volume_format.hpp"

namespace ages {
namespace volume {
namespace {

constexpr uint32_t kMaxPoolSlots = 1u << 20;

uint32_t entry_mip(uint32_t entry) { return (entry >> 24) & 0xFu; }

uint32_t entry_make(const ages_volume_pool_desc& d, uint32_t slot, uint32_t mip)
{
    const uint32_t x = slot % d.tiles[0];
    const uint32_t y = (slot / d.tiles[0]) % d.tiles[1];
    const uint32_t z = slot / (d.tiles[0] * d.tiles[1]);
    return AGES_VOLUME_PAGE_RESIDENT | x | (y << 8) | (z << 16) | (mip << 24);
}

void tile_bytes_of(const ages_volume_pool_desc& d, uint32_t* a, uint32_t* b)
{
    *a = kTileStored * d.channels_a * format_bytes(d.format_a);
    *b = kTileStored * d.channels_b * format_bytes(d.format_b);
}

bool pool_matches(const ages_volume_pool_desc& d, const ages_volume_asset_info& info)
{
    return d.format_a == info.format_a && d.format_b == info.format_b && d.channels_a == info.channels_a &&
           d.channels_b == info.channels_b;
}

bool pool_desc_valid(const ages_volume_pool_desc& d)
{
    if (d.format_a == AGES_VOLUME_FORMAT_NONE || !format_valid(d.format_a, d.channels_a) ||
        !format_valid(d.format_b, d.channels_b))
        return false;
    uint64_t slots = 1;
    for (uint32_t a = 0; a < 3; ++a) {
        if (d.tiles[a] < 1 || d.tiles[a] > AGES_VOLUME_MAX_POOL_TILES) return false;
        slots *= d.tiles[a];
    }
    return slots <= kMaxPoolSlots;
}

Asset* asset_mutable(Context& c, uint64_t id)
{
    uint32_t index = 0;
    if (!c.asset_index.find(id, &index) || index >= c.assets.size()) return nullptr;
    return c.assets[index];
}

uint32_t find_binding(const World& w, uint64_t asset_id, uint64_t pool)
{
    for (uint32_t i = 0; i < w.bindings.size(); ++i)
        if (w.bindings[i] && w.bindings[i]->asset_id == asset_id && w.bindings[i]->pool == pool) return i;
    return kNone;
}

uint64_t frame_page_total(const ages_volume_asset_info& info)
{
    uint64_t n = 0;
    for (uint32_t m = 0; m < info.mip_count; ++m) n += page_count(info.voxels, m);
    return n;
}

// Page buffer index of mip m inside a frame range that starts at `base`.
uint32_t mip_base(const ages_volume_asset_info& info, uint32_t base, uint32_t mip)
{
    for (uint32_t m = 0; m < mip; ++m) base += page_count(info.voxels, m);
    return base;
}

void set_page(World& w, uint32_t index, uint32_t value)
{
    if (w.page_values[index] == value) return;
    w.page_values[index] = value;
    if (!w.page_is_dirty[index]) {
        // page_dirty is reserved to the mirror's size, so this cannot fail.
        w.page_is_dirty[index] = 1;
        w.page_dirty.push(index);
    }
}

// Sets (mip, page) and the descendants that `want` accepts.
template <class Want>
void spread(World& w, const ages_volume_asset_info& info, uint32_t base, uint32_t mip, const uint32_t page[3],
            uint32_t value, Want want)
{
    const uint32_t px = mip_pages(info.voxels[0], mip), py = mip_pages(info.voxels[1], mip);
    set_page(w, mip_base(info, base, mip) + page[0] + px * (page[1] + py * page[2]), value);
    for (uint32_t k = mip; k-- > 0;) {
        const uint32_t shift = mip - k;
        const uint32_t kx = mip_pages(info.voxels[0], k), ky = mip_pages(info.voxels[1], k),
                       kz = mip_pages(info.voxels[2], k);
        const uint32_t at = mip_base(info, base, k);
        const uint32_t x1 = ((page[0] + 1u) << shift) < kx ? ((page[0] + 1u) << shift) : kx;
        const uint32_t y1 = ((page[1] + 1u) << shift) < ky ? ((page[1] + 1u) << shift) : ky;
        const uint32_t z1 = ((page[2] + 1u) << shift) < kz ? ((page[2] + 1u) << shift) : kz;
        for (uint32_t z = page[2] << shift; z < z1; ++z)
            for (uint32_t y = page[1] << shift; y < y1; ++y)
                for (uint32_t x = page[0] << shift; x < x1; ++x) {
                    const uint32_t index = at + x + kx * (y + ky * z);
                    if (want(w.page_values[index])) set_page(w, index, value);
                }
    }
}

struct SlotTile {
    const Asset* asset;
    ages_volume_file_tile tile;
    uint32_t page[3];
    uint32_t base;   // frame range, or kNone
};

bool slot_tile(Context& c, const World& w, uint64_t pool_id, const Slot& s, SlotTile* out)
{
    const Asset* a = asset_find(c, s.asset_id);
    if (!a || a->info.content_hash != s.content_hash || s.frame >= a->info.frame_count) return false;
    const ages_volume_file_header h = read_header(a->metadata);
    const ages_volume_file_frame frame = read_frame(a->metadata, h.frame_table_offset, s.frame);
    if (s.tile >= frame.tile_count) return false;
    out->asset = a;
    out->tile = read_tile(a->metadata, frame, s.tile);
    out->page[0] = out->tile.coord & 0xFFu;
    out->page[1] = (out->tile.coord >> 8) & 0xFFu;
    out->page[2] = (out->tile.coord >> 16) & 0xFFu;
    const uint32_t b = find_binding(w, s.asset_id, pool_id);
    out->base = b == kNone ? kNone : w.bindings[b]->frame_base[s.frame];
    return true;
}

void publish(Context& c, World& w, uint64_t pool_id, const Pool& pool, uint32_t slot)
{
    SlotTile t = {};
    if (!slot_tile(c, w, pool_id, pool.slots[slot], &t) || t.base == kNone) return;
    const uint32_t mip = t.tile.mip;
    spread(w, t.asset->info, t.base, mip, t.page, entry_make(pool.desc, slot, mip),
           [mip](uint32_t old) { return old == 0 || entry_mip(old) > mip; });
}

void unpublish(Context& c, World& w, uint64_t pool_id, const Pool& pool, uint32_t slot)
{
    SlotTile t = {};
    if (!slot_tile(c, w, pool_id, pool.slots[slot], &t) || t.base == kNone) return;
    const ages_volume_asset_info& info = t.asset->info;
    const uint32_t mip = t.tile.mip;
    const uint32_t old_value = entry_make(pool.desc, slot, mip);
    uint32_t parent = 0;
    if (mip + 1u < info.mip_count) {
        const uint32_t m = mip + 1u;
        const uint32_t px = mip_pages(info.voxels[0], m), py = mip_pages(info.voxels[1], m);
        parent = w.page_values[mip_base(info, t.base, m) + t.page[0] / 2u +
                               px * (t.page[1] / 2u + py * (t.page[2] / 2u))];
    }
    spread(w, info, t.base, mip, t.page, parent, [old_value](uint32_t v) { return v == old_value; });
}

void slot_release(Pool& pool, Slot& s)
{
    if (s.state == kSlotFree) return;
    if (s.pinned) --pool.pinned;
    memset(&s, 0, sizeof(s));
    --pool.used;
}

void zero_range(World& w, uint32_t base, uint64_t count)
{
    for (uint64_t i = 0; i < count; ++i) set_page(w, uint32_t(base + i), 0);
}

bool range_less(const uint64_t& x, const uint64_t& y) { return x < y; }

// First fit between the ranges the bindings hold. Returns kNone if none fits.
uint32_t range_alloc(Context& c, World& w, uint64_t size)
{
    Array<uint64_t> used;  // start << 32 | length
    used.init(c.host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < w.bindings.size(); ++i) {
        const Binding* b = w.bindings[i];
        if (!b) continue;
        const Asset* a = asset_find(c, b->asset_id);
        if (!a) continue;
        const uint64_t length = frame_page_total(a->info);
        for (uint32_t f = 0; f < b->frame_base.size(); ++f)
            if (b->frame_base[f] != kNone && !used.push((uint64_t(b->frame_base[f]) << 32) | length)) return kNone;
    }
    sort_inplace(used.data(), used.size(), range_less);
    uint64_t at = 0;
    for (uint32_t i = 0; i < used.size(); ++i) {
        const uint64_t start = used[i] >> 32;
        if (start >= at + size) break;
        const uint64_t end = start + (used[i] & 0xFFFFFFFFull);
        if (end > at) at = end;
    }
    if (at + size > w.desc.page_buffer_entries) return kNone;
    const uint32_t high = uint32_t(at + size);
    if (high > w.page_values.size() &&
        (!w.page_dirty.reserve(high) || !w.page_is_dirty.resize(high) || !w.page_values.resize(high)))
        return kNone;
    return uint32_t(at);
}

bool demanded(const World& w, uint32_t binding, uint32_t frame)
{
    for (uint32_t i = 0; i < w.demand.size(); ++i)
        if (w.demand[i].binding == binding && w.demand[i].frame == frame) return true;
    return false;
}

// Makes room by dropping the page ranges of frames nobody asked for. Their tiles
// stay resident and are published again when the frame is demanded.
void ranges_reclaim(Context& c, World& w)
{
    for (uint32_t i = 0; i < w.bindings.size(); ++i) {
        Binding* b = w.bindings[i];
        if (!b) continue;
        const Asset* a = asset_find(c, b->asset_id);
        if (!a) continue;
        for (uint32_t f = 0; f < b->frame_base.size(); ++f) {
            if (b->frame_base[f] == kNone || demanded(w, i, f)) continue;
            zero_range(w, b->frame_base[f], frame_page_total(a->info));
            b->frame_base[f] = kNone;
        }
    }
}

// ---- stream_update helpers ---------------------------------------------------
struct SlotKey {
    uint64_t asset_id;
    uint32_t frame;
    uint32_t tile;
    uint32_t slot;
};

bool key_less(const SlotKey& x, const SlotKey& y)
{
    if (x.asset_id != y.asset_id) return x.asset_id < y.asset_id;
    if (x.frame != y.frame) return x.frame < y.frame;
    return x.tile < y.tile;
}

uint32_t key_find(const Array<SlotKey>& keys, uint64_t asset_id, uint32_t frame, uint32_t tile)
{
    const SlotKey k = {asset_id, frame, tile, 0};
    uint32_t lo = 0, hi = keys.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2u;
        if (key_less(keys[mid], k)) lo = mid + 1u;
        else hi = mid;
    }
    return lo < keys.size() && !key_less(k, keys[lo]) ? keys[lo].slot : kNone;
}

bool demand_same_less(const Demand& x, const Demand& y)
{
    return x.binding != y.binding ? x.binding < y.binding : x.frame < y.frame;
}

bool demand_priority_less(const Demand& x, const Demand& y)
{
    if (x.priority != y.priority) return x.priority > y.priority;
    return demand_same_less(x, y);
}

bool lru_less(const uint64_t& x, const uint64_t& y) { return x < y; }  // last_used << 32 | slot

struct Update {
    Array<SlotKey> keys[AGES_VOLUME_MAX_POOLS];
    uint32_t cursor[AGES_VOLUME_MAX_POOLS];
    uint32_t unmet[AGES_VOLUME_MAX_POOLS];
    uint8_t* requests;
    uint32_t stride;
    uint32_t capacity;
    uint32_t count;
    uint64_t pending_bytes;
    ages_result result;
};

// Touches or requests every tile of one mip of one frame.
void visit_mip(Context& c, World& w, Update& u, const Demand& d, uint32_t mip)
{
    Binding& b = *w.bindings[d.binding];
    const Asset* a = asset_find(c, b.asset_id);
    if (!a || !w.pool_ids.valid(b.pool)) return;
    const ages_volume_asset_info& info = a->info;
    if (d.frame >= info.frame_count || mip >= info.mip_count) return;
    const uint32_t pool_index = HandlePool::index(b.pool);
    Pool& pool = w.pools[pool_index];
    const ages_volume_file_header h = read_header(a->metadata);
    const ages_volume_file_frame frame = read_frame(a->metadata, h.frame_table_offset, d.frame);
    const bool root = mip == info.mip_count - 1u;
    uint32_t bytes_a, bytes_b;
    tile_bytes_of(pool.desc, &bytes_a, &bytes_b);

    const uint32_t pages = page_count(info.voxels, mip);
    for (uint32_t p = 0; p < pages; ++p) {
        const uint32_t entry = read_page(a->metadata, frame, mip, p);
        if (entry == 0) continue;
        const uint32_t tile = entry - 1u;
        const uint32_t found = key_find(u.keys[pool_index], b.asset_id, d.frame, tile);
        if (found != kNone) {
            Slot& s = pool.slots[found];
            if (s.state == kSlotEvicting) continue;
            s.last_used = w.frame;
            if (root && !s.pinned) {
                s.pinned = 1;
                ++pool.pinned;
            }
            continue;
        }
        // Roots ignore the byte budget so a small budget cannot stall a volume.
        if (u.count >= u.capacity || u.count >= w.quality.max_requests_per_frame ||
            (!root && u.pending_bytes + bytes_a + bytes_b > w.quality.max_pending_bytes))
            return;
        uint32_t slot = u.cursor[pool_index];
        while (slot < pool.slots.size() && pool.slots[slot].state != kSlotFree) ++slot;
        u.cursor[pool_index] = slot;
        if (slot >= pool.slots.size()) {
            ++u.unmet[pool_index];
            if (root && pool.pinned >= pool.slots.size()) u.result = AGES_VOLUME_ERR_POOL_FULL;
            continue;
        }
        uint32_t base[AGES_VOLUME_MAX_MIPS];
        const ages_result r = binding_page_bases(c, w, d.binding, d.frame, base);
        if (r != AGES_OK) {
            u.result = r;
            return;
        }
        const ages_volume_file_tile t = read_tile(a->metadata, frame, tile);
        Slot& s = pool.slots[slot];
        s.asset_id = b.asset_id;
        s.content_hash = info.content_hash;
        s.request_id = ++w.next_request_id;
        s.frame = d.frame;
        s.tile = tile;
        s.state = kSlotRequested;
        s.pinned = root ? 1u : 0u;
        s.last_used = w.frame;
        ++pool.used;
        if (root) ++pool.pinned;

        ages_volume_load_request q = {};
        q.request_id = s.request_id;
        q.asset_id = b.asset_id;
        q.file_offset = t.payload_offset;
        q.pool.id = b.pool;
        q.slot[0] = slot % pool.desc.tiles[0];
        q.slot[1] = (slot / pool.desc.tiles[0]) % pool.desc.tiles[1];
        q.slot[2] = slot / (pool.desc.tiles[0] * pool.desc.tiles[1]);
        q.bytes_a = bytes_a;
        q.bytes_b = bytes_b;
        q.mip = mip;
        q.priority = (root ? 0x80000000u : 0u) | (0x7FFFFFFFu - u.count);
        memcpy(u.requests + uint64_t(u.count) * u.stride, &q, sizeof(q));
        ++u.count;
        u.pending_bytes += bytes_a + bytes_b;
        w.bytes_requested_total += bytes_a + bytes_b;
    }
}

void evict(Context& c, World& w, uint64_t pool_id, Pool& pool, uint32_t wanted)
{
    Array<uint64_t> candidates;
    candidates.init(c.host, AGES_MEM_TEMP);
    uint32_t evicting = 0;
    for (uint32_t i = 0; i < pool.slots.size(); ++i) {
        const Slot& s = pool.slots[i];
        if (s.state == kSlotEvicting) ++evicting;
        if (s.state == kSlotResident && !s.pinned && s.last_used < w.frame &&
            !candidates.push((uint64_t(s.last_used) << 32) | i))
            return;
    }
    if (wanted <= evicting) return;
    wanted -= evicting;
    sort_inplace(candidates.data(), candidates.size(), lru_less);
    for (uint32_t i = 0; i < candidates.size() && i < wanted; ++i) {
        const uint32_t slot = uint32_t(candidates[i]);
        unpublish(c, w, pool_id, pool, slot);
        pool.slots[slot].state = kSlotEvicting;
        ++w.evictions_last_update;
    }
}

}  // namespace

// ---- pools -------------------------------------------------------------------
ages_result pool_create(Context& c, World& w, const ages_volume_pool_desc& desc, ages_volume_pool* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (!pool_desc_valid(desc)) return AGES_ERR_INVALID_ARG;
    if (w.pool_ids.size() >= w.desc.max_pools || w.pool_ids.size() >= AGES_VOLUME_MAX_POOLS) return AGES_ERR_STATE;
    const uint64_t id = w.pool_ids.alloc();
    if (id == AGES_NULL_ID) return AGES_ERR_OUT_OF_MEMORY;
    Pool& pool = w.pools[HandlePool::index(id)];
    pool.desc = desc;
    pool.used = pool.pinned = 0;
    pool.slots.init(c.host);
    if (!pool.slots.resize(desc.tiles[0] * desc.tiles[1] * desc.tiles[2])) {
        w.pool_ids.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    out->id = id;
    return AGES_OK;
}

ages_result pool_destroy(Context&, World& w, ages_volume_pool pool)
{
    if (!w.pool_ids.valid(pool.id)) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = 0; i < w.bindings.size(); ++i)
        if (w.bindings[i] && w.bindings[i]->pool == pool.id) return AGES_ERR_STATE;
    Pool& p = w.pools[HandlePool::index(pool.id)];
    p.slots.reset();
    p.used = p.pinned = 0;
    w.pool_ids.free(pool.id);
    return AGES_OK;
}

ages_result pool_info(const World& w, ages_volume_pool pool, ages_volume_pool_info* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    if (!w.pool_ids.valid(pool.id)) return AGES_ERR_INVALID_HANDLE;
    const Pool& p = w.pools[HandlePool::index(pool.id)];
    ages_volume_pool_info info = {};
    info.size = sizeof(info);
    info.version = AGES_VOLUME_POOL_INFO_VERSION;
    for (uint32_t a = 0; a < 3; ++a) info.texture_voxels[a] = p.desc.tiles[a] * AGES_VOLUME_TILE_STORED;
    info.slot_count = p.slots.size();
    info.used_slots = p.used;
    info.pinned_slots = p.pinned;
    tile_bytes_of(p.desc, &info.bytes_per_tile_a, &info.bytes_per_tile_b);
    info.total_bytes = uint64_t(info.slot_count) * (info.bytes_per_tile_a + info.bytes_per_tile_b);
    *out = info;
    return AGES_OK;
}

// ---- bindings ----------------------------------------------------------------
ages_result binding_acquire(Context& c, World& w, uint64_t asset_id, uint32_t* out_binding)
{
    Asset* a = asset_mutable(c, asset_id);
    if (!a) return AGES_ERR_NOT_FOUND;
    for (uint32_t i = 0; i < w.bindings.size(); ++i)
        if (w.bindings[i] && w.bindings[i]->asset_id == asset_id) {
            ++w.bindings[i]->refs;
            *out_binding = i;
            return AGES_OK;
        }
    uint64_t pool = AGES_NULL_ID;
    for (uint32_t i = 0; i < w.pool_ids.size() && pool == AGES_NULL_ID; ++i)
        if (pool_matches(w.pools[w.pool_ids.index_at(i)].desc, a->info)) pool = w.pool_ids.id_at(i);
    if (pool == AGES_NULL_ID) return AGES_ERR_UNSUPPORTED;

    uint32_t index = 0;
    while (index < w.bindings.size() && w.bindings[index]) ++index;
    if (index == w.bindings.size() && !w.bindings.push(nullptr)) return AGES_ERR_OUT_OF_MEMORY;
    Binding* b = c.host.create<Binding>();
    if (!b) return AGES_ERR_OUT_OF_MEMORY;
    b->frame_base.init(c.host);
    if (!b->frame_base.resize(a->info.frame_count)) {
        c.host.destroy(b);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t f = 0; f < b->frame_base.size(); ++f) b->frame_base[f] = kNone;
    b->asset_id = asset_id;
    b->pool = pool;
    b->refs = 1;
    w.bindings[index] = b;
    ++a->users;
    *out_binding = index;
    return AGES_OK;
}

void binding_release(Context& c, World& w, uint32_t binding)
{
    if (binding >= w.bindings.size() || !w.bindings[binding]) return;
    Binding* b = w.bindings[binding];
    if (--b->refs) return;
    Asset* a = asset_mutable(c, b->asset_id);
    if (a) {
        for (uint32_t f = 0; f < b->frame_base.size(); ++f)
            if (b->frame_base[f] != kNone) zero_range(w, b->frame_base[f], frame_page_total(a->info));
        --a->users;
    }
    for (uint32_t i = w.demand.size(); i-- > 0;)
        if (w.demand[i].binding == binding) w.demand.remove_at(i);
    c.host.destroy(b);
    w.bindings[binding] = nullptr;
}

ages_result binding_page_bases(Context& c, World& w, uint32_t binding, uint32_t frame,
                               uint32_t out_base[AGES_VOLUME_MAX_MIPS])
{
    if (binding >= w.bindings.size() || !w.bindings[binding]) return AGES_ERR_INVALID_HANDLE;
    Binding& b = *w.bindings[binding];
    const Asset* a = asset_find(c, b.asset_id);
    if (!a || frame >= b.frame_base.size()) return AGES_ERR_INVALID_ARG;
    if (b.frame_base[frame] == kNone) {
        const uint64_t size = frame_page_total(a->info);
        uint32_t base = range_alloc(c, w, size);
        if (base == kNone) {
            ranges_reclaim(c, w);
            base = range_alloc(c, w, size);
        }
        if (base == kNone) return AGES_VOLUME_ERR_PAGE_BUFFER_FULL;
        b.frame_base[frame] = base;
        if (w.pool_ids.valid(b.pool)) {
            const Pool& pool = w.pools[HandlePool::index(b.pool)];
            for (uint32_t s = 0; s < pool.slots.size(); ++s)
                if (pool.slots[s].state == kSlotResident && pool.slots[s].asset_id == b.asset_id &&
                    pool.slots[s].frame == frame)
                    publish(c, w, b.pool, pool, s);
        }
    }
    uint32_t at = b.frame_base[frame];
    for (uint32_t m = 0; m < AGES_VOLUME_MAX_MIPS; ++m) {
        out_base[m] = m < a->info.mip_count ? at : 0u;
        if (m < a->info.mip_count) at += page_count(a->info.voxels, m);
    }
    return AGES_OK;
}

bool binding_roots_resident(const Context& c, const World& w, uint32_t binding, uint32_t frame)
{
    if (binding >= w.bindings.size() || !w.bindings[binding]) return false;
    const Binding& b = *w.bindings[binding];
    const Asset* a = asset_find(c, b.asset_id);
    if (!a || frame >= a->info.frame_count || !w.pool_ids.valid(b.pool)) return false;
    const ages_volume_file_header h = read_header(a->metadata);
    const ages_volume_file_frame f = read_frame(a->metadata, h.frame_table_offset, frame);
    const uint32_t entry = read_page(a->metadata, f, a->info.mip_count - 1u, 0);  // one root page
    if (entry == 0) return true;
    const Pool& pool = w.pools[HandlePool::index(b.pool)];
    for (uint32_t s = 0; s < pool.slots.size(); ++s) {
        const Slot& slot = pool.slots[s];
        if (slot.state == kSlotResident && slot.asset_id == b.asset_id && slot.frame == frame &&
            slot.tile == entry - 1u && slot.content_hash == a->info.content_hash)
            return true;
    }
    return false;
}

bool demand_add(World& w, const Demand& demand)
{
    if (demand.binding >= w.bindings.size() || !w.bindings[demand.binding]) return false;
    return w.demand.push(demand);
}

// ---- streaming ---------------------------------------------------------------
ages_result stream_update(Context& c, World& w, const ages_view& out_requests, uint32_t* out_count)
{
    if (!out_count) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    if (out_requests.count && (!out_requests.data || out_requests.stride < sizeof(ages_volume_load_request)))
        return AGES_ERR_INVALID_ARG;
    ++w.frame;
    w.evictions_last_update = 0;

    Update u;
    u.requests = static_cast<uint8_t*>(out_requests.data);
    u.stride = out_requests.stride;
    u.capacity = out_requests.count > 0xFFFFu ? 0xFFFFu : uint32_t(out_requests.count);
    u.count = 0;
    u.pending_bytes = 0;
    u.result = AGES_OK;

    // Index the occupied slots; drop tiles of assets that went away or changed.
    for (uint32_t p = 0; p < AGES_VOLUME_MAX_POOLS; ++p) {
        u.keys[p].init(c.host, AGES_MEM_TEMP);
        u.cursor[p] = u.unmet[p] = 0;
    }
    for (uint32_t i = 0; i < w.pool_ids.size(); ++i) {
        const uint32_t p = w.pool_ids.index_at(i);
        Pool& pool = w.pools[p];
        uint32_t bytes_a, bytes_b;
        tile_bytes_of(pool.desc, &bytes_a, &bytes_b);
        for (uint32_t s = 0; s < pool.slots.size(); ++s) {
            Slot& slot = pool.slots[s];
            if (slot.state == kSlotFree) continue;
            const Asset* a = asset_find(c, slot.asset_id);
            if (!a || a->info.content_hash != slot.content_hash) {
                slot_release(pool, slot);
                continue;
            }
            if (slot.state == kSlotRequested) u.pending_bytes += bytes_a + bytes_b;
            const SlotKey k = {slot.asset_id, slot.frame, slot.tile, s};
            if (!u.keys[p].push(k)) return AGES_ERR_OUT_OF_MEMORY;
        }
        sort_inplace(u.keys[p].data(), u.keys[p].size(), key_less);
    }

    // One demand per (binding, frame): the finest mip and highest priority.
    sort_inplace(w.demand.data(), w.demand.size(), demand_same_less);
    uint32_t n = 0;
    for (uint32_t i = 0; i < w.demand.size(); ++i) {
        const Demand d = w.demand[i];
        if (n && w.demand[n - 1u].binding == d.binding && w.demand[n - 1u].frame == d.frame) {
            Demand& m = w.demand[n - 1u];
            if (d.finest_mip < m.finest_mip) m.finest_mip = d.finest_mip;
            if (d.priority > m.priority) m.priority = d.priority;
        } else {
            w.demand[n++] = d;
        }
    }
    w.demand.resize(n);
    sort_inplace(w.demand.data(), w.demand.size(), demand_priority_less);

    // Every root first, then finer mips in priority order, coarse to fine.
    for (uint32_t i = 0; i < w.demand.size(); ++i) {
        const Demand d = w.demand[i];
        const Asset* a = asset_find(c, w.bindings[d.binding]->asset_id);
        if (a) visit_mip(c, w, u, d, a->info.mip_count - 1u);
    }
    for (uint32_t i = 0; i < w.demand.size(); ++i) {
        const Demand d = w.demand[i];
        const Asset* a = asset_find(c, w.bindings[d.binding]->asset_id);
        if (!a) continue;
        for (uint32_t m = a->info.mip_count - 1u; m-- > d.finest_mip;) visit_mip(c, w, u, d, m);
    }

    for (uint32_t i = 0; i < w.pool_ids.size(); ++i) {
        const uint32_t p = w.pool_ids.index_at(i);
        Pool& pool = w.pools[p];
        // Roots of frames no longer demanded become evictable.
        for (uint32_t s = 0; s < pool.slots.size(); ++s) {
            Slot& slot = pool.slots[s];
            if (slot.pinned && slot.state == kSlotResident && slot.last_used + 1u < w.frame) {
                slot.pinned = 0;
                --pool.pinned;
            }
        }
        if (u.unmet[p]) evict(c, w, w.pool_ids.id_at(i), pool, u.unmet[p]);
    }
    w.demand.clear();
    *out_count = u.count;
    return u.result;
}

ages_result stream_complete(Context& c, World& w, const ages_volume_load_result* results, uint32_t count)
{
    if (count && !results) return AGES_ERR_INVALID_ARG;
    for (uint32_t r = 0; r < count; ++r) {
        bool found = false;
        for (uint32_t i = 0; i < w.pool_ids.size() && !found; ++i) {
            const uint32_t p = w.pool_ids.index_at(i);
            Pool& pool = w.pools[p];
            for (uint32_t s = 0; s < pool.slots.size(); ++s) {
                Slot& slot = pool.slots[s];
                if (slot.state != kSlotRequested || slot.request_id != results[r].request_id) continue;
                found = true;
                const Asset* a = asset_find(c, slot.asset_id);
                if (results[r].status != AGES_OK || !a || a->info.content_hash != slot.content_hash) {
                    slot_release(pool, slot);
                } else {
                    slot.state = kSlotResident;
                    publish(c, w, w.pool_ids.id_at(i), pool, s);
                }
                break;
            }
        }
    }
    return AGES_OK;
}

ages_result collect_page_updates(World& w, const ages_view& out_updates, uint32_t* out_count, uint32_t* out_remaining)
{
    if (!out_count || !out_remaining) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    *out_remaining = w.page_dirty.size();
    if (out_updates.count && (!out_updates.data || out_updates.stride < sizeof(ages_volume_page_update)))
        return AGES_ERR_INVALID_ARG;
    const uint32_t total = w.page_dirty.size();
    const uint32_t n = out_updates.count < total ? uint32_t(out_updates.count) : total;
    uint8_t* out = static_cast<uint8_t*>(out_updates.data);
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t index = w.page_dirty[i];
        const ages_volume_page_update u = {index, w.page_values[index]};
        memcpy(out + uint64_t(i) * out_updates.stride, &u, sizeof(u));
        w.page_is_dirty[index] = 0;
    }
    if (n && n < total) memmove(w.page_dirty.data(), w.page_dirty.data() + n, size_t(total - n) * 4u);
    w.page_dirty.resize(total - n);
    *out_count = n;
    *out_remaining = total - n;

    // Every removal has been handed out: evicted slots may be reused.
    if (total == n)
        for (uint32_t i = 0; i < w.pool_ids.size(); ++i) {
            Pool& pool = w.pools[w.pool_ids.index_at(i)];
            for (uint32_t s = 0; s < pool.slots.size(); ++s)
                if (pool.slots[s].state == kSlotEvicting) slot_release(pool, pool.slots[s]);
        }
    return AGES_OK;
}

void world_release_streaming(Context& c, World& w)
{
    for (uint32_t i = 0; i < w.bindings.size(); ++i) {
        if (!w.bindings[i]) continue;
        w.bindings[i]->refs = 1;
        binding_release(c, w, i);
    }
    w.bindings.reset();
    for (uint32_t p = 0; p < AGES_VOLUME_MAX_POOLS; ++p) {
        w.pools[p].slots.reset();
        w.pools[p].used = w.pools[p].pinned = 0;
    }
    w.pool_ids.clear();
    w.page_values.reset();
    w.page_dirty.reset();
    w.page_is_dirty.reset();
    w.demand.reset();
}

// ---- state (chunk VOLP) ------------------------------------------------------
bool pools_save(const World& w, BlobWriter& out)
{
    if (!out.begin_chunk(AGES_FOURCC('V', 'O', 'L', 'P'), 1, AGES_CHUNK_REQUIRED)) return false;
    if (!w.pool_ids.save(out)) return false;
    for (uint32_t i = 0; i < w.pool_ids.size(); ++i) {
        const Pool& pool = w.pools[w.pool_ids.index_at(i)];
        uint32_t resident = 0;
        for (uint32_t s = 0; s < pool.slots.size(); ++s)
            if (pool.slots[s].state == kSlotResident) ++resident;
        out.put(pool.desc);  // no padding (_pad0 is a field)
        out.put(resident);
        for (uint32_t s = 0; s < pool.slots.size(); ++s) {
            const Slot& slot = pool.slots[s];
            if (slot.state != kSlotResident) continue;
            out.put(s);
            out.put(slot.asset_id);
            out.put(slot.content_hash);
            out.put(slot.frame);
            out.put(slot.tile);
            out.put(slot.pinned);
            out.put(slot.last_used);
        }
    }
    return out.end_chunk();
}

// The reader's current chunk is VOLP. On failure the caller discards the world.
ages_result pools_load(Context& c, World& w, BlobReader& in)
{
    ages_result r = w.pool_ids.load(in);
    if (r != AGES_OK) return r;
    if (w.pool_ids.size() > AGES_VOLUME_MAX_POOLS) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < w.pool_ids.size(); ++i) {
        if (w.pool_ids.index_at(i) >= AGES_VOLUME_MAX_POOLS) return AGES_ERR_CORRUPT_DATA;
        Pool& pool = w.pools[w.pool_ids.index_at(i)];
        uint32_t resident = 0;
        if (in.get(&pool.desc) != AGES_OK || in.get(&resident) != AGES_OK || !pool_desc_valid(pool.desc))
            return AGES_ERR_CORRUPT_DATA;
        const uint32_t slots = pool.desc.tiles[0] * pool.desc.tiles[1] * pool.desc.tiles[2];
        if (resident > slots) return AGES_ERR_CORRUPT_DATA;
        pool.slots.init(c.host);
        if (!pool.slots.resize(slots)) return AGES_ERR_OUT_OF_MEMORY;
        pool.used = pool.pinned = 0;
        for (uint32_t k = 0; k < resident; ++k) {
            uint32_t index = 0;
            Slot s = {};
            if (in.get(&index) != AGES_OK || in.get(&s.asset_id) != AGES_OK || in.get(&s.content_hash) != AGES_OK ||
                in.get(&s.frame) != AGES_OK || in.get(&s.tile) != AGES_OK || in.get(&s.pinned) != AGES_OK ||
                in.get(&s.last_used) != AGES_OK || index >= slots || pool.slots[index].state != kSlotFree ||
                s.pinned > 1u)
                return AGES_ERR_CORRUPT_DATA;
            // A tile survives only if the re-registered asset is the same file.
            const Asset* a = asset_find(c, s.asset_id);
            if (!a || a->info.content_hash != s.content_hash || s.frame >= a->info.frame_count ||
                !pool_matches(pool.desc, a->info))
                continue;
            const ages_volume_file_header h = read_header(a->metadata);
            if (s.tile >= read_frame(a->metadata, h.frame_table_offset, s.frame).tile_count) continue;
            s.state = kSlotResident;
            pool.slots[index] = s;
            ++pool.used;
            pool.pinned += s.pinned;
        }
    }
    return AGES_OK;
}

ages_result pools_rebuild_pages(Context& c, World& w)
{
    for (uint32_t i = 0; i < w.pool_ids.size(); ++i) {
        const Pool& pool = w.pools[w.pool_ids.index_at(i)];
        const uint64_t pool_id = w.pool_ids.id_at(i);
        for (uint32_t s = 0; s < pool.slots.size(); ++s) {
            if (pool.slots[s].state != kSlotResident) continue;
            const uint32_t b = find_binding(w, pool.slots[s].asset_id, pool_id);
            if (b == kNone || pool.slots[s].frame >= w.bindings[b]->frame_base.size() ||
                w.bindings[b]->frame_base[pool.slots[s].frame] != kNone)
                continue;  // allocating a frame publishes all of its resident tiles
            uint32_t base[AGES_VOLUME_MAX_MIPS];
            const ages_result r = binding_page_bases(c, w, b, pool.slots[s].frame, base);
            if (r != AGES_OK && r != AGES_VOLUME_ERR_PAGE_BUFFER_FULL) return r;
        }
    }
    // The host's buffer is stale after a swap: rewrite everything.
    for (uint32_t i = 0; i < w.page_values.size(); ++i)
        if (!w.page_is_dirty[i]) {
            w.page_is_dirty[i] = 1;
            if (!w.page_dirty.push(i)) return AGES_ERR_OUT_OF_MEMORY;
        }
    return AGES_OK;
}

}  // namespace volume
}  // namespace ages
