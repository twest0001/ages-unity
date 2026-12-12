// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The "sobj" library: ABI glue, storage, the spatial hash and the state blob.
// Claim rules and tag matching live in epic/ (see docs/SOURCES.md).
//
// Layout: a context holds the templates and up to 64 worlds. A world holds its
// tag table, objects, claims, pending events and a uniform 3D grid whose cells
// list slot positions, so a query only walks the cells its sphere touches.

#include <stdint.h>
#include <string.h>

#include "ages/ages_sobj.h"
#include "ages/core/core.hpp"

#include "epic/slot_rules.hpp"

namespace {

using ages::Array;
using ages::BlobReader;
using ages::BlobWriter;
using ages::HandlePool;
using ages::HashMap64;
using ages::Host;
using ages::TagDef;
using ages::TagTable;
using ages::sobj::SlotRuntime;
namespace dm = ages::dmath;

constexpr uint32_t kMaxEvents = 1u << 20;
constexpr uint32_t kChunkWorlds = AGES_FOURCC('S', 'O', 'W', 'P');
constexpr uint32_t kChunkWorld = AGES_FOURCC('S', 'O', 'W', 'D');
constexpr uint32_t kChunkVersion = 1;
constexpr int32_t kCellLimit = (1 << 20) - 1;

struct Slot {
    SlotRuntime rt;
    ages_vec3 pos;  // world position, cached
    uint32_t cell;  // index into World::cells
};

struct Template;

// The fields a query reads come first.
struct Object {
    const Template* tmpl;  // the registered template (stable across re-registration)
    ages_sobj_tags tags;
    uint32_t enabled;
    uint32_t slot_count;
    Slot* slots;  // null for a free pool entry
    uint64_t template_id;
    uint64_t user;
    ages_transform xf;
};

struct ClaimRec {
    uint64_t object;
    uint32_t slot;
    uint32_t _pad0;
};

// Slot positions and states are kept in the cells, so a query only touches an
// object once a slot is near enough and in a wanted state.
struct CellEntry {
    float x, y, z;
    uint32_t object;      // pool index
    uint32_t generation;  // of the object's handle
    uint16_t slot;
    uint16_t state;   // AGES_SOBJ_SLOT_*, 0 when the object is disabled
    uint32_t tags;    // index into World::tag_groups
};

// A distinct (slot tags, object tags) pair. There are few of them, so queries
// match tags without touching objects or templates.
struct TagGroup {
    ages_sobj_tags slot;
    ages_sobj_tags object;
};

// Plain data so cells sit by value in one array. entries == null: a freed cell.
struct Cell {
    uint64_t key;
    CellEntry* entries;
    uint32_t count;
    uint32_t capacity;
};

struct Template {
    uint64_t id;
    Array<ages_sobj_slot_desc> slots;
    Template(Host h, uint64_t i) : id(i), slots(h, AGES_MEM_ASSET) {}
};

int32_t cell_coord(float v, float inv_size)
{
    const float f = __builtin_floorf(v * inv_size);
    if (!(f > static_cast<float>(-kCellLimit))) return -kCellLimit;
    if (f > static_cast<float>(kCellLimit)) return kCellLimit;
    return static_cast<int32_t>(f);
}

uint64_t cell_key(int32_t x, int32_t y, int32_t z)
{
    const uint64_t bias = 1u << 20;
    return ((static_cast<uint64_t>(x + static_cast<int64_t>(bias))) << 42)
         | ((static_cast<uint64_t>(y + static_cast<int64_t>(bias))) << 21)
         | static_cast<uint64_t>(z + static_cast<int64_t>(bias));
}

struct World {
    Host host;
    float cell_size;
    float inv_cell;
    TagTable tags;
    HandlePool pool;
    Array<Object> objects;     // by pool index
    HandlePool claim_pool;
    Array<ClaimRec> claims;    // by claim pool index
    Array<ages_sobj_event> events;
    HashMap64 cell_map;        // cell key -> index in cells
    Array<Cell> cells;
    Array<uint32_t> free_cells;
    Array<TagGroup> tag_groups;  // derived from objects and templates, not saved
    HashMap64 group_map;         // content hash (+ probe) -> index
    // Box of cells used since the grid was last empty; queries are clipped to it.
    int32_t cell_min[3] = { 0, 0, 0 };
    int32_t cell_max[3] = { 0, 0, 0 };

    World(Host h, float size)
        : host(h), cell_size(size), inv_cell(1.0f / size), tags(h), pool(h, AGES_SOBJ_MAX_OBJECTS),
          objects(h), claim_pool(h), claims(h), events(h), cell_map(h), cells(h), free_cells(h), tag_groups(h),
          group_map(h)
    {
    }

    ~World()
    {
        for (uint32_t i = 0; i < objects.size(); ++i)
            host.free(objects[i].slots);
        for (uint32_t i = 0; i < cells.size(); ++i)
            host.free(cells[i].entries);
    }

    Object* object(uint64_t id)
    {
        return pool.valid(id) ? &objects[HandlePool::index(id)] : nullptr;
    }

    bool intern_tags(const ages_sobj_tags& slot, const ages_sobj_tags& object, uint32_t* out)
    {
        TagGroup g = {};
        for (uint32_t i = 0; i < slot.count; ++i)
            g.slot.ids[g.slot.count++] = slot.ids[i];
        for (uint32_t i = 0; i < object.count; ++i)
            g.object.ids[g.object.count++] = object.ids[i];
        uint64_t key = 14695981039346656037ull;
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&g);
        for (uint32_t i = 0; i < sizeof(g); ++i)
            key = (key ^ bytes[i]) * 1099511628211ull;
        uint32_t index;
        for (; group_map.find(key, &index); ++key) {
            if (memcmp(&tag_groups[index], &g, sizeof(g)) == 0) {
                *out = index;
                return true;
            }
        }
        index = tag_groups.size();
        if (!tag_groups.push(g)) return false;
        if (!group_map.set(key, index)) {
            tag_groups.pop();
            return false;
        }
        *out = index;
        return true;
    }

    // ---- grid ----------------------------------------------------------------
    bool grid_insert(Slot& s, uint32_t obj, uint32_t slot)
    {
        uint32_t group;
        if (!intern_tags(objects[obj].tmpl->slots[slot].tags, objects[obj].tags, &group)) return false;
        const int32_t at[3] = { cell_coord(s.pos.x, inv_cell), cell_coord(s.pos.y, inv_cell),
                                cell_coord(s.pos.z, inv_cell) };
        const uint64_t key = cell_key(at[0], at[1], at[2]);
        uint32_t index;
        if (!cell_map.find(key, &index)) {
            const bool first = cells.size() == free_cells.size();
            if (!free_cells.empty()) {
                index = free_cells.back();
                free_cells.pop();
            } else {
                index = cells.size();
                // Keep room so that freeing a cell can never fail.
                if (!free_cells.reserve(index + 1) || !cells.resize(index + 1)) return false;
            }
            cells[index] = { key, nullptr, 0, 0 };
            if (!cell_map.set(key, index)) {
                free_cells.push(index);
                return false;
            }
            for (int i = 0; i < 3; ++i) {
                if (first || at[i] < cell_min[i]) cell_min[i] = at[i];
                if (first || at[i] > cell_max[i]) cell_max[i] = at[i];
            }
        }
        Cell& c = cells[index];
        if (c.count == c.capacity) {
            const uint32_t capacity = c.capacity ? c.capacity * 2 : 8;
            CellEntry* bigger = host.alloc<CellEntry>(capacity, AGES_MEM_STATE);
            if (!bigger) {
                if (c.count == 0) free_cell(index);
                return false;
            }
            if (c.count) memcpy(bigger, c.entries, size_t(c.count) * sizeof(CellEntry));
            host.free(c.entries);
            c.entries = bigger;
            c.capacity = capacity;
        }
        s.cell = index;
        c.entries[c.count++] = { s.pos.x, s.pos.y, s.pos.z, obj, HandlePool::generation(pool.id_of_index(obj)),
                                 static_cast<uint16_t>(slot), entry_state(obj, s), group };
        return true;
    }

    void free_cell(uint32_t index)
    {
        cell_map.erase(cells[index].key);
        host.free(cells[index].entries);
        cells[index] = { 0, nullptr, 0, 0 };
        free_cells.push(index);
    }

    CellEntry* find_entry(const Slot& s, uint32_t obj, uint32_t slot)
    {
        if (s.cell >= cells.size()) return nullptr;
        Cell& c = cells[s.cell];
        for (uint32_t i = 0; i < c.count; ++i)
            if (c.entries[i].object == obj && c.entries[i].slot == slot) return &c.entries[i];
        return nullptr;
    }

    void grid_remove(const Slot& s, uint32_t obj, uint32_t slot)
    {
        CellEntry* e = find_entry(s, obj, slot);
        if (!e) return;
        Cell& c = cells[s.cell];
        *e = c.entries[--c.count];
        if (c.count == 0) free_cell(s.cell);
    }

    uint16_t entry_state(uint32_t obj, const Slot& s) const
    {
        return objects[obj].enabled ? static_cast<uint16_t>(s.rt.state) : 0;
    }

    // Copy a slot's state into its cell entry after it changed.
    void sync_state(uint32_t obj, uint32_t slot)
    {
        const Slot& s = objects[obj].slots[slot];
        if (CellEntry* e = find_entry(s, obj, slot)) e->state = entry_state(obj, s);
    }

    // ---- events and claims ---------------------------------------------------
    void emit(int32_t kind, uint32_t slot, uint64_t object_id, uint64_t claim, uint64_t claimer)
    {
        if (events.size() >= kMaxEvents) {
            host.logf(AGES_LOG_WARN, "sobj", "event queue full; dropping the oldest event");
            events.remove_at(0);
        }
        ages_sobj_event ev = {};
        ev.kind = kind;
        ev.slot = slot;
        ev.object.id = object_id;
        ev.claim.id = claim;
        ev.claimer = claimer;
        if (!events.push(ev))
            host.logf(AGES_LOG_ERROR, "sobj", "out of memory; an event was lost");
    }

    // Abort the claims of slots [first, slot_count) of one object.
    void invalidate_slots(uint32_t obj, uint32_t first)
    {
        Object& o = objects[obj];
        const uint64_t object_id = pool.id_of_index(obj);
        for (uint32_t i = first; i < o.slot_count; ++i) {
            SlotRuntime rt = o.slots[i].rt;
            ages::sobj::abort_all(&rt, 1, [&](uint32_t, uint64_t claim, uint64_t claimer) {
                emit(AGES_SOBJ_EVENT_INVALIDATED, i, object_id, claim, claimer);
                claim_pool.free(claim);
            });
            o.slots[i].rt = rt;
            sync_state(obj, i);
        }
    }

    void compose_slot(Object& o, const Template& t, uint32_t slot)
    {
        o.slots[slot].pos = dm::transform_point(o.xf, t.slots[slot].local.pos);
    }

    // Recompute positions and grid membership after a transform change.
    void place(uint32_t obj, const Template& t)
    {
        Object& o = objects[obj];
        for (uint32_t i = 0; i < o.slot_count; ++i) {
            grid_remove(o.slots[i], obj, i);
            compose_slot(o, t, i);
            if (!grid_insert(o.slots[i], obj, i))
                host.logf(AGES_LOG_ERROR, "sobj", "out of memory; a slot is missing from queries");
        }
    }

    void destroy_object(uint32_t obj)
    {
        invalidate_slots(obj, 0);
        Object& o = objects[obj];
        for (uint32_t i = 0; i < o.slot_count; ++i)
            grid_remove(o.slots[i], obj, i);
        host.free(o.slots);
        memset(static_cast<void*>(&o), 0, sizeof(o));
        pool.free(pool.id_of_index(obj));
    }
};

}  // namespace

struct ages_plugin_ctx {
    Host host;
    HandlePool world_pool;
    Array<World*> worlds;        // by pool index
    Array<Template*> templates;  // sorted by id

    explicit ages_plugin_ctx(Host h) : host(h), world_pool(h, AGES_SOBJ_MAX_WORLDS), worlds(h), templates(h) {}

    World* world(ages_sobj_world w)
    {
        return world_pool.valid(w.id) ? worlds[HandlePool::index(w.id)] : nullptr;
    }

    uint32_t template_lower_bound(uint64_t id) const
    {
        uint32_t lo = 0, hi = templates.size();
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2;
            if (templates[mid]->id < id) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }

    Template* find_template(uint64_t id) const
    {
        const uint32_t i = template_lower_bound(id);
        return i < templates.size() && templates[i]->id == id ? templates[i] : nullptr;
    }

    void clear_state()
    {
        for (uint32_t i = 0; i < worlds.size(); ++i)
            host.destroy(worlds[i]);
        worlds.clear();
        world_pool.clear();
    }
};

namespace {

bool finite3(ages_vec3 v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

bool valid_transform(const ages_transform& t)
{
    return finite3(t.pos) && finite3(t.scale) && __builtin_isfinite(t.rot.x) && __builtin_isfinite(t.rot.y)
        && __builtin_isfinite(t.rot.z) && __builtin_isfinite(t.rot.w);
}

bool valid_tags(const ages_sobj_tags& t) { return t.count <= AGES_SOBJ_MAX_TAGS; }

bool valid_query(const ages_sobj_query& q)
{
    return finite3(q.center) && q.radius >= 0.0f && __builtin_isfinite(q.radius) && valid_tags(q.require_all)
        && valid_tags(q.require_any) && valid_tags(q.exclude);
}

// ---- queries -----------------------------------------------------------------

struct Hit {
    float distance_sq;
    uint64_t object;
    uint32_t slot;
};

bool hit_less(float da, uint64_t oa, uint32_t sa, const ages_sobj_query_result& b)
{
    if (da != b.distance_sq) return da < b.distance_sq;
    if (oa != b.object.id) return oa < b.object.id;
    return sa < b.slot;
}

bool result_less(const ages_sobj_query_result& a, const ages_sobj_query_result& b)
{
    return hit_less(a.distance_sq, a.object.id, a.slot, b);
}

// The k best hits, kept as a max-heap in the caller's output slice.
struct TopK {
    uint8_t* data;
    uint32_t stride;
    uint32_t cap;
    uint32_t count;
    uint32_t total;  // matches seen (all of them only when counting)
    bool counting;   // every match must be visited, to report how many there are

    ages_sobj_query_result& at(uint32_t i) { return *reinterpret_cast<ages_sobj_query_result*>(data + uint64_t(i) * stride); }

    void sift_down(uint32_t i, uint32_t n)
    {
        for (;;) {
            uint32_t c = 2 * i + 1;
            if (c >= n) return;
            if (c + 1 < n && result_less(at(c), at(c + 1))) ++c;
            if (!result_less(at(i), at(c))) return;
            const ages_sobj_query_result t = at(i);
            at(i) = at(c);
            at(c) = t;
            i = c;
        }
    }

    // Nothing farther than this can change the output.
    float bound(float radius_sq)
    {
        return !counting && cap > 0 && count == cap ? at(0).distance_sq : radius_sq;
    }

    void push(const Hit& h)
    {
        ++total;
        if (count < cap) {
            uint32_t i = count++;
            ages_sobj_query_result r;
            r.object.id = h.object;
            r.slot = h.slot;
            r.distance_sq = h.distance_sq;
            while (i > 0) {
                const uint32_t p = (i - 1) / 2;
                if (!result_less(at(p), r)) break;
                at(i) = at(p);
                i = p;
            }
            at(i) = r;
        } else if (cap > 0 && hit_less(h.distance_sq, h.object, h.slot, at(0))) {
            at(0).object.id = h.object;
            at(0).slot = h.slot;
            at(0).distance_sq = h.distance_sq;
            sift_down(0, count);
        }
    }

    void sort()
    {
        for (uint32_t n = count; n > 1;) {
            --n;
            const ages_sobj_query_result t = at(0);
            at(0) = at(n);
            at(n) = t;
            sift_down(0, n);
        }
    }
};

void run_query(const World& w, const ages_sobj_query& q, TopK& top)
{
    const float r2 = q.radius * q.radius;
    float bound = r2;
    auto is_a = [&w](uint32_t tag, uint32_t ancestor) { return tag == ancestor || w.tags.matches(tag, ancestor); };

    auto visit = [&](const Cell& cell) {
        const CellEntry* e = cell.entries;
        for (uint32_t i = 0, n = cell.count; i < n; ++i) {
            const float dx = e[i].x - q.center.x, dy = e[i].y - q.center.y, dz = e[i].z - q.center.z;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (!(d2 <= bound)) continue;
            if (!(q.state_mask & e[i].state)) continue; // also drops disabled objects
            const TagGroup& g = w.tag_groups[e[i].tags];
            const SlotRuntime rt = { e[i].state, 0, 0, 0 };
            if (!ages::sobj::slot_matches(q, rt, g.slot, g.object, true, is_a)) continue;
            const Hit hit = { d2, (uint64_t(e[i].generation) << 32) | (e[i].object + 1u), e[i].slot };
            top.push(hit);
            bound = top.bound(r2);
        }
    };

    if (w.cells.size() == w.free_cells.size()) return; // empty grid
    auto lowest = [&](float v, int axis) {
        const int32_t c = cell_coord(v, w.inv_cell);
        return c > w.cell_min[axis] ? c : w.cell_min[axis];
    };
    auto highest = [&](float v, int axis) {
        const int32_t c = cell_coord(v, w.inv_cell);
        return c < w.cell_max[axis] ? c : w.cell_max[axis];
    };
    const int32_t x0 = lowest(q.center.x - q.radius, 0), x1 = highest(q.center.x + q.radius, 0);
    const int32_t y0 = lowest(q.center.y - q.radius, 1), y1 = highest(q.center.y + q.radius, 1);
    const int32_t z0 = lowest(q.center.z - q.radius, 2), z1 = highest(q.center.z + q.radius, 2);
    if (x0 > x1 || y0 > y1 || z0 > z1) return;
    const double box = (double(x1) - x0 + 1) * (double(y1) - y0 + 1) * (double(z1) - z0 + 1);
    if (box > double(w.cells.size())) {
        // A huge radius: walking the occupied cells is cheaper.
        for (uint32_t i = 0; i < w.cells.size(); ++i)
            visit(w.cells[i]);
        return;
    }

    // How far a cell is from the centre along one axis (squared), with a margin
    // for rounding. Clamped edge cells hold points from further out.
    auto gap = [&w](int32_t cell, float c) {
        if (cell <= -kCellLimit || cell >= kCellLimit) return 0.0f;
        const float margin = w.cell_size * 1e-3f + __builtin_fabsf(c) * 1e-6f;
        const float lo = static_cast<float>(cell) * w.cell_size - margin;
        const float hi = static_cast<float>(cell + 1) * w.cell_size + margin;
        const float d = c < lo ? lo - c : (c > hi ? c - hi : 0.0f);
        return d * d;
    };
    // Occupied cells, nearest first, so the bound tightens early. A box too big
    // for the list is walked in order.
    constexpr uint32_t kNear = 64;
    struct Near {
        float gap;
        uint32_t cell;
    } near[kNear];
    uint32_t count = 0;
    const bool sorted = box <= double(kNear);
    for (int32_t x = x0; x <= x1; ++x) {
        const float gx = gap(x, q.center.x);
        if (gx > bound) continue;
        for (int32_t y = y0; y <= y1; ++y) {
            const float gxy = gx + gap(y, q.center.y);
            if (gxy > bound) continue;
            for (int32_t z = z0; z <= z1; ++z) {
                const float g = gxy + gap(z, q.center.z);
                uint32_t index;
                if (g > bound || !w.cell_map.find(cell_key(x, y, z), &index)) continue;
                if (!sorted) {
                    visit(w.cells[index]);
                    continue;
                }
                uint32_t at = count++;
                for (; at > 0 && near[at - 1].gap > g; --at)
                    near[at] = near[at - 1];
                near[at] = { g, index };
            }
        }
    }
    for (uint32_t i = 0; i < count && near[i].gap <= bound; ++i)
        visit(w.cells[near[i].cell]);
}

// ---- table functions ---------------------------------------------------------

ages_result AGES_CALL world_create(ages_plugin_ctx* ctx, const ages_sobj_world_desc* desc, ages_sobj_world* out)
{
    if (!ctx || !desc || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (desc->size < sizeof(*desc) || !(desc->cell_size > 1e-6f) || !__builtin_isfinite(desc->cell_size))
        return AGES_ERR_INVALID_ARG;
    World* w = ctx->host.create<World>(ctx->host, desc->cell_size);
    if (!w) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t id = ctx->world_pool.alloc();
    if (id == AGES_NULL_ID || (HandlePool::index(id) >= ctx->worlds.size() && !ctx->worlds.resize(HandlePool::index(id) + 1))) {
        if (id != AGES_NULL_ID) ctx->world_pool.free(id);
        ctx->host.destroy(w);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    if (desc->object_capacity && desc->object_capacity <= AGES_SOBJ_MAX_OBJECTS) w->objects.reserve(desc->object_capacity);
    if (desc->claim_capacity && desc->claim_capacity <= AGES_SOBJ_MAX_OBJECTS) w->claims.reserve(desc->claim_capacity);
    if (desc->event_capacity && desc->event_capacity <= kMaxEvents) w->events.reserve(desc->event_capacity);
    ctx->worlds[HandlePool::index(id)] = w;
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL world_destroy(ages_plugin_ctx* ctx, ages_sobj_world world)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    ctx->host.destroy(w);
    ctx->worlds[HandlePool::index(world.id)] = nullptr;
    ctx->world_pool.free(world.id);
    return AGES_OK;
}

ages_result AGES_CALL tags_define(ages_plugin_ctx* ctx, ages_sobj_world world, const ages_sobj_tag_def* defs, uint32_t count)
{
    if (!ctx || (count && !defs)) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (count > AGES_SOBJ_MAX_TAG_DEFS) return AGES_ERR_INVALID_ARG;
    // A bound on the table, counting repeated definitions as new ones.
    if (w->tags.size() + count > AGES_SOBJ_MAX_TAG_DEFS) {
        uint32_t fresh = 0;
        for (uint32_t i = 0; i < count; ++i)
            fresh += !w->tags.contains(defs[i].id);
        if (w->tags.size() + fresh > AGES_SOBJ_MAX_TAG_DEFS) return AGES_ERR_INVALID_ARG;
    }
    Array<TagDef> copy(ctx->host, AGES_MEM_TEMP);
    if (!copy.reserve(count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        const TagDef d = { defs[i].id, defs[i].parent_id };
        copy.push(d);
    }
    return w->tags.define(copy.data(), copy.size());
}

// Apply a (new or changed) template to every object that uses it.
void rebind_template(ages_plugin_ctx* ctx, const Template& t)
{
    for (uint32_t wi = 0; wi < ctx->worlds.size(); ++wi) {
        World* w = ctx->worlds[wi];
        if (!w) continue;
        for (uint32_t i = 0; i < w->pool.size(); ++i) {
            const uint32_t oi = w->pool.index_at(i);
            Object& o = w->objects[oi];
            if (o.template_id != t.id) continue;
            const uint32_t n = t.slots.size();
            o.tmpl = &t;
            if (n != o.slot_count) {
                Slot* slots = ctx->host.alloc<Slot>(n, AGES_MEM_STATE);
                if (!slots) {
                    ctx->host.logf(AGES_LOG_ERROR, "sobj", "out of memory rebinding a template; object destroyed");
                    w->destroy_object(oi);
                    --i;
                    continue;
                }
                memset(static_cast<void*>(slots), 0, size_t(n) * sizeof(Slot));
                if (o.slot_count > n) w->invalidate_slots(oi, n);
                for (uint32_t s = 0; s < o.slot_count; ++s)
                    w->grid_remove(o.slots[s], oi, s);
                for (uint32_t s = 0; s < n; ++s) {
                    if (s < o.slot_count) slots[s].rt = o.slots[s].rt;
                    else ages::sobj::slot_reset(slots[s].rt);
                    slots[s].cell = UINT32_MAX;
                }
                ctx->host.free(o.slots);
                o.slots = slots;
                o.slot_count = n;
            }
            w->place(oi, t);
        }
    }
}

ages_result AGES_CALL template_register(ages_plugin_ctx* ctx, uint64_t template_id, const ages_sobj_template_desc* desc)
{
    if (!ctx || !desc || desc->size < sizeof(*desc) || !desc->slots || desc->slot_count == 0
        || desc->slot_count > AGES_SOBJ_MAX_SLOTS)
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < desc->slot_count; ++i)
        if (!valid_transform(desc->slots[i].local) || !valid_tags(desc->slots[i].tags))
            return AGES_ERR_INVALID_ARG;
    Array<ages_sobj_slot_desc> slots(ctx->host, AGES_MEM_ASSET);
    if (!slots.append(desc->slots, desc->slot_count)) return AGES_ERR_OUT_OF_MEMORY;
    Template* t = ctx->find_template(template_id);
    if (!t) {
        t = ctx->host.create<Template>(ctx->host, template_id);
        if (!t) return AGES_ERR_OUT_OF_MEMORY;
        if (!ctx->templates.insert(ctx->template_lower_bound(template_id), t)) {
            ctx->host.destroy(t);
            return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    t->slots.swap(slots);
    rebind_template(ctx, *t);
    return AGES_OK;
}

ages_result AGES_CALL template_unregister(ages_plugin_ctx* ctx, uint64_t template_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const uint32_t at = ctx->template_lower_bound(template_id);
    if (at >= ctx->templates.size() || ctx->templates[at]->id != template_id) return AGES_ERR_NOT_FOUND;
    for (uint32_t wi = 0; wi < ctx->worlds.size(); ++wi) {
        World* w = ctx->worlds[wi];
        if (!w) continue;
        for (uint32_t i = 0; i < w->pool.size(); ++i)
            if (w->objects[w->pool.index_at(i)].template_id == template_id) return AGES_ERR_STATE;
    }
    ctx->host.destroy(ctx->templates[at]);
    ctx->templates.remove_at(at);
    return AGES_OK;
}

ages_result AGES_CALL object_create(ages_plugin_ctx* ctx, ages_sobj_world world, uint64_t template_id,
                                    const ages_transform* transform, const ages_sobj_tags* tags, uint64_t user,
                                    ages_sobj_object* out)
{
    if (!ctx || !transform || !out) return AGES_ERR_INVALID_ARG;
    out->id = AGES_NULL_ID;
    if (!valid_transform(*transform) || (tags && !valid_tags(*tags))) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const Template* t = ctx->find_template(template_id);
    if (!t) return AGES_ERR_NOT_FOUND;
    const uint32_t n = t->slots.size();
    Slot* slots = ctx->host.alloc<Slot>(n, AGES_MEM_STATE);
    if (!slots) return AGES_ERR_OUT_OF_MEMORY;
    const uint64_t id = w->pool.alloc();
    const uint32_t oi = HandlePool::index(id);
    if (id == AGES_NULL_ID || (oi >= w->objects.size() && !w->objects.resize(oi + 1))) {
        if (id != AGES_NULL_ID) w->pool.free(id);
        ctx->host.free(slots);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    Object& o = w->objects[oi];
    memset(static_cast<void*>(&o), 0, sizeof(o));
    o.template_id = template_id;
    o.tmpl = t;
    o.user = user;
    o.xf = *transform;
    o.xf._pad0 = o.xf._pad1 = 0.0f;
    if (tags)
        for (uint32_t i = 0; i < tags->count; ++i)
            o.tags.ids[o.tags.count++] = tags->ids[i];
    o.enabled = 1;
    o.slot_count = n;
    o.slots = slots;
    memset(static_cast<void*>(slots), 0, size_t(n) * sizeof(Slot));
    for (uint32_t i = 0; i < n; ++i) {
        ages::sobj::slot_reset(slots[i].rt);
        slots[i].cell = UINT32_MAX;
    }
    w->place(oi, *t);
    out->id = id;
    return AGES_OK;
}

ages_result AGES_CALL object_destroy(ages_plugin_ctx* ctx, ages_sobj_world world, ages_sobj_object object)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w || !w->pool.valid(object.id)) return AGES_ERR_INVALID_HANDLE;
    w->destroy_object(HandlePool::index(object.id));
    return AGES_OK;
}

ages_result AGES_CALL object_set_enabled(ages_plugin_ctx* ctx, ages_sobj_world world, ages_sobj_object object,
                                         uint32_t enabled)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    Object* o = w ? w->object(object.id) : nullptr;
    if (!o) return AGES_ERR_INVALID_HANDLE;
    const uint32_t value = enabled != 0;
    if (o->enabled == value) return AGES_OK;
    o->enabled = value;
    const uint32_t oi = HandlePool::index(object.id);
    if (!value) w->invalidate_slots(oi, 0);
    for (uint32_t i = 0; i < o->slot_count; ++i)
        w->sync_state(oi, i);
    return AGES_OK;
}

ages_result AGES_CALL objects_set_transforms(ages_plugin_ctx* ctx, ages_sobj_world world, const ages_sobj_object* objects,
                                             const ages_transform* transforms, uint32_t count)
{
    if (!ctx || (count && (!objects || !transforms))) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    ages_result first = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        Object* o = w->object(objects[i].id);
        ages_result r = AGES_OK;
        if (!o) r = AGES_ERR_INVALID_HANDLE;
        else if (!valid_transform(transforms[i])) r = AGES_ERR_INVALID_ARG;
        else {
            o->xf = transforms[i];
            o->xf._pad0 = o->xf._pad1 = 0.0f;
            const Template* t = ctx->find_template(o->template_id);
            if (t) w->place(HandlePool::index(objects[i].id), *t);
        }
        if (first == AGES_OK) first = r;
    }
    return first;
}

ages_result AGES_CALL query(ages_plugin_ctx* ctx, ages_sobj_world world, const ages_sobj_query* q,
                            ages_sobj_query_result* out, uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !q || !out_count || (capacity && !out) || !valid_query(*q)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    const World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    TopK top = { reinterpret_cast<uint8_t*>(out), sizeof(*out), capacity < q->max_results ? capacity : q->max_results,
                 0, 0, capacity < q->max_results };
    run_query(*w, *q, top);
    const uint32_t wanted = top.total < q->max_results ? top.total : q->max_results;
    *out_count = wanted;
    if (wanted > capacity) return AGES_ERR_BUFFER_TOO_SMALL;
    top.sort();
    return AGES_OK;
}

ages_result AGES_CALL query_range(ages_plugin_ctx* ctx, ages_sobj_world world, const ages_cview* queries_in,
                                  uint32_t begin, uint32_t end, uint32_t per_query, const ages_view* results_in,
                                  const ages_view* counts_in)
{
    if (!ctx || !queries_in || !results_in || !counts_in || begin > end) return AGES_ERR_INVALID_ARG;
    const ages_cview queries = *queries_in;
    const ages_view results = *results_in, counts = *counts_in;
    const World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (begin == end) return AGES_OK;
    if (!queries.data || !results.data || !counts.data || end > queries.count || end > counts.count
        || uint64_t(end) * per_query > results.count || queries.stride < sizeof(ages_sobj_query)
        || results.stride < sizeof(ages_sobj_query_result) || counts.stride < sizeof(uint32_t))
        return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    for (uint32_t i = begin; i < end; ++i) {
        ages_sobj_query q;
        memcpy(&q, static_cast<const uint8_t*>(queries.data) + uint64_t(i) * queries.stride, sizeof(q));
        TopK top = { static_cast<uint8_t*>(results.data) + uint64_t(i) * per_query * results.stride, results.stride,
                     per_query < q.max_results ? per_query : q.max_results, 0, 0, false };
        if (valid_query(q)) {
            run_query(*w, q, top);
            top.sort();
        } else {
            first = AGES_ERR_INVALID_ARG;
        }
        memcpy(static_cast<uint8_t*>(counts.data) + uint64_t(i) * counts.stride, &top.count, sizeof(uint32_t));
    }
    return first;
}

ages_result AGES_CALL claim_batch(ages_plugin_ctx* ctx, ages_sobj_world world, const ages_sobj_claim_request* requests,
                                  uint32_t count, ages_sobj_claim_result* out)
{
    if (!ctx || (count && (!requests || !out))) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_sobj_claim_request& rq = requests[i];
        ages_sobj_claim_result& res = out[i];
        res.claim.id = AGES_NULL_ID;
        res._pad0 = 0;
        Object* o = w->object(rq.object.id);
        if (!o) {
            res.result = AGES_ERR_INVALID_HANDLE;
        } else if (rq.slot >= o->slot_count) {
            res.result = AGES_ERR_INVALID_ARG;
        } else if (!ages::sobj::can_be_claimed(o->slots[rq.slot].rt, o->enabled != 0)) {
            res.result = AGES_ERR_STATE;
        } else {
            const uint64_t claim = w->claim_pool.alloc();
            const uint32_t ci = HandlePool::index(claim);
            if (claim == AGES_NULL_ID || (ci >= w->claims.size() && !w->claims.resize(ci + 1))) {
                if (claim != AGES_NULL_ID) w->claim_pool.free(claim);
                res.result = AGES_ERR_OUT_OF_MEMORY;
                continue;
            }
            const ClaimRec rec = { rq.object.id, rq.slot, 0 };
            w->claims[ci] = rec;
            ages::sobj::slot_claim(o->slots[rq.slot].rt, o->enabled != 0, claim, rq.claimer);
            w->sync_state(HandlePool::index(rq.object.id), rq.slot);
            w->emit(AGES_SOBJ_EVENT_CLAIMED, rq.slot, rq.object.id, claim, rq.claimer);
            res.claim.id = claim;
            res.result = AGES_OK;
        }
    }
    return AGES_OK;
}

ages_result AGES_CALL use_claim(ages_plugin_ctx* ctx, ages_sobj_world world, ages_sobj_claim claim)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w || !w->claim_pool.valid(claim.id)) return AGES_ERR_INVALID_HANDLE;
    const ClaimRec rec = w->claims[HandlePool::index(claim.id)];
    Object* o = w->object(rec.object);
    if (!o || rec.slot >= o->slot_count) return AGES_ERR_INTERNAL;
    if (!ages::sobj::slot_occupy(o->slots[rec.slot].rt, o->enabled != 0, claim.id)) return AGES_ERR_STATE;
    w->sync_state(HandlePool::index(rec.object), rec.slot);
    return AGES_OK;
}

ages_result AGES_CALL release_claim(ages_plugin_ctx* ctx, ages_sobj_world world, ages_sobj_claim claim)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    if (!w || !w->claim_pool.valid(claim.id)) return AGES_ERR_INVALID_HANDLE;
    const ClaimRec rec = w->claims[HandlePool::index(claim.id)];
    Object* o = w->object(rec.object);
    if (!o || rec.slot >= o->slot_count) return AGES_ERR_INTERNAL;
    const uint64_t claimer = o->slots[rec.slot].rt.claimer;
    if (!ages::sobj::slot_release(o->slots[rec.slot].rt, claim.id)) return AGES_ERR_INTERNAL;
    w->sync_state(HandlePool::index(rec.object), rec.slot);
    w->emit(AGES_SOBJ_EVENT_RELEASED, rec.slot, rec.object, claim.id, claimer);
    w->claim_pool.free(claim.id);
    return AGES_OK;
}

ages_result AGES_CALL slot_get(ages_plugin_ctx* ctx, ages_sobj_world world, ages_sobj_object object, uint32_t slot,
                               ages_sobj_slot_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world);
    Object* o = w ? w->object(object.id) : nullptr;
    if (!o) return AGES_ERR_INVALID_HANDLE;
    if (slot >= o->slot_count) return AGES_ERR_INVALID_ARG;
    const Template* t = ctx->find_template(o->template_id);
    if (!t) return AGES_ERR_NOT_FOUND;
    out->world = dm::transform_compose(o->xf, t->slots[slot].local);
    out->state = o->slots[slot].rt.state;
    out->enabled = o->enabled;
    out->claimer = o->slots[slot].rt.claimer;
    out->claim.id = o->slots[slot].rt.user;
    return AGES_OK;
}

ages_result AGES_CALL events_drain(ages_plugin_ctx* ctx, ages_sobj_world world, ages_sobj_event* out, uint32_t capacity,
                                   uint32_t* out_count)
{
    if (!ctx || !out_count || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    World* w = ctx->world(world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const uint32_t total = w->events.size();
    const uint32_t n = total < capacity ? total : capacity;
    if (n) {
        memcpy(out, w->events.data(), size_t(n) * sizeof(*out));
        memmove(w->events.data(), w->events.data() + n, size_t(total - n) * sizeof(*out));
        w->events.resize(total - n);
    }
    *out_count = n;
    return AGES_OK;
}

const ages_sobj_api kApi = {
    sizeof(ages_sobj_api), AGES_SOBJ_API_MINOR,
    world_create, world_destroy, tags_define, template_register, template_unregister, object_create, object_destroy,
    object_set_enabled, objects_set_transforms, query, query_range, claim_batch, use_claim, release_claim, slot_get,
    events_drain,
};

// ---- state -------------------------------------------------------------------

bool save_world(const World& w, BlobWriter& b)
{
    b.put(w.cell_size);
    w.tags.save(b);
    w.pool.save(b);
    for (uint32_t i = 0; i < w.pool.size(); ++i) {
        const Object& o = w.objects[w.pool.index_at(i)];
        b.put(o.template_id);
        b.put(o.user);
        b.put(o.xf);
        b.put(o.tags);
        b.put(o.enabled);
        b.put(o.slot_count);
        for (uint32_t s = 0; s < o.slot_count; ++s)
            b.put(o.slots[s].rt);
    }
    w.claim_pool.save(b);
    for (uint32_t i = 0; i < w.claim_pool.size(); ++i)
        b.put(w.claims[w.claim_pool.index_at(i)]);
    const uint32_t events = w.events.size();
    b.put(events);
    if (events) b.write(w.events.data(), uint64_t(events) * sizeof(ages_sobj_event));
    return b.ok();
}

#define READ(v)                                   \
    do {                                          \
        const ages_result r_ = b.get(&(v));       \
        if (r_ != AGES_OK) return r_;             \
    } while (0)

// Everything in the chunk is untrusted: every index and cross reference is
// checked before it is used.
ages_result load_world(ages_plugin_ctx* ctx, World& w, BlobReader& b)
{
    ages_result r = w.tags.load(b);
    if (r != AGES_OK) return r;
    if (w.tags.size() > AGES_SOBJ_MAX_TAG_DEFS) return AGES_ERR_CORRUPT_DATA;
    r = w.pool.load(b);
    if (r != AGES_OK) return r;
    if (w.pool.slot_count() > AGES_SOBJ_MAX_OBJECTS) return AGES_ERR_CORRUPT_DATA;
    if (!w.objects.resize(w.pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    uint64_t claimed_slots = 0;
    for (uint32_t i = 0; i < w.pool.size(); ++i) {
        Object& o = w.objects[w.pool.index_at(i)];
        READ(o.template_id);
        READ(o.user);
        READ(o.xf);
        READ(o.tags);
        READ(o.enabled);
        uint32_t n;
        READ(n);
        if (!valid_transform(o.xf) || !valid_tags(o.tags) || o.enabled > 1 || n == 0 || n > AGES_SOBJ_MAX_SLOTS)
            return AGES_ERR_CORRUPT_DATA;
        o.slots = ctx->host.alloc<Slot>(n, AGES_MEM_STATE);
        if (!o.slots) return AGES_ERR_OUT_OF_MEMORY;
        memset(static_cast<void*>(o.slots), 0, size_t(n) * sizeof(Slot));
        o.slot_count = n;
        for (uint32_t s = 0; s < n; ++s) {
            SlotRuntime rt;
            READ(rt);
            const bool free_slot = rt.state == AGES_SOBJ_SLOT_FREE && rt.user == 0 && rt.claimer == 0;
            const bool held = (rt.state == AGES_SOBJ_SLOT_CLAIMED || rt.state == AGES_SOBJ_SLOT_IN_USE) && rt.user != 0
                           && o.enabled;
            if (!free_slot && !held) return AGES_ERR_CORRUPT_DATA;
            claimed_slots += held;
            rt._pad0 = 0;
            o.slots[s].rt = rt;
            o.slots[s].cell = UINT32_MAX;
        }
        o.tmpl = ctx->find_template(o.template_id);
        if (!o.tmpl) {
            ctx->host.logf(AGES_LOG_ERROR, "sobj", "state needs template %llu, which is not registered",
                           static_cast<unsigned long long>(o.template_id));
            return AGES_ERR_NOT_FOUND;
        }
    }
    r = w.claim_pool.load(b);
    if (r != AGES_OK) return r;
    // One claim per held slot, and each points back at its slot.
    if (w.claim_pool.size() != claimed_slots) return AGES_ERR_CORRUPT_DATA;
    if (!w.claims.resize(w.claim_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < w.claim_pool.size(); ++i) {
        ClaimRec rec;
        READ(rec);
        const Object* o = w.object(rec.object);
        if (!o || rec.slot >= o->slot_count || o->slots[rec.slot].rt.user != w.claim_pool.id_at(i))
            return AGES_ERR_CORRUPT_DATA;
        rec._pad0 = 0;
        w.claims[w.claim_pool.index_at(i)] = rec;
    }
    uint32_t events;
    READ(events);
    if (events > kMaxEvents) return AGES_ERR_CORRUPT_DATA;
    r = b.read_array(&w.events, events);
    if (r != AGES_OK) return r;
    // Rebuild the grid, then adapt objects whose template changed size.
    for (uint32_t i = 0; i < w.pool.size(); ++i) {
        const uint32_t oi = w.pool.index_at(i);
        const Template* t = ctx->find_template(w.objects[oi].template_id);
        if (t->slots.size() == w.objects[oi].slot_count) w.place(oi, *t);
    }
    return AGES_OK;
}

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out)
{
    if (!ctx || !out || !out->write) return AGES_ERR_INVALID_ARG;
    BlobWriter b(ctx->host, "sobj", AGES_SOBJ_STATE_SCHEMA);
    b.begin_chunk(kChunkWorlds, kChunkVersion, AGES_CHUNK_REQUIRED);
    ctx->world_pool.save(b);
    b.end_chunk();
    for (uint32_t i = 0; i < ctx->world_pool.size(); ++i) {
        b.begin_chunk(kChunkWorld, kChunkVersion, AGES_CHUNK_REQUIRED);
        save_world(*ctx->worlds[ctx->world_pool.index_at(i)], b);
        b.end_chunk();
    }
    return b.finish(out);
}

ages_result load_chunks(ages_plugin_ctx* ctx, BlobReader& b)
{
    bool have_pool = false;
    uint32_t next_world = 0;
    ages_state_chunk chunk;
    while (b.next_chunk(&chunk)) {
        if (chunk.tag == kChunkWorlds) {
            if (chunk.version != kChunkVersion || have_pool) return AGES_ERR_CORRUPT_DATA;
            const ages_result r = ctx->world_pool.load(b);
            if (r != AGES_OK) return r;
            if (ctx->world_pool.slot_count() > AGES_SOBJ_MAX_WORLDS) return AGES_ERR_CORRUPT_DATA;
            if (!ctx->worlds.resize(ctx->world_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
            have_pool = true;
        } else if (chunk.tag == kChunkWorld) {
            if (chunk.version != kChunkVersion || !have_pool || next_world >= ctx->world_pool.size())
                return AGES_ERR_CORRUPT_DATA;
            float cell_size;
            READ(cell_size);
            if (!(cell_size > 1e-6f) || !__builtin_isfinite(cell_size)) return AGES_ERR_CORRUPT_DATA;
            World* w = ctx->host.create<World>(ctx->host, cell_size);
            if (!w) return AGES_ERR_OUT_OF_MEMORY;
            ctx->worlds[ctx->world_pool.index_at(next_world++)] = w;
            const ages_result r = load_world(ctx, *w, b);
            if (r != AGES_OK) return r;
        } else if (chunk.flags & AGES_CHUNK_REQUIRED) {
            return AGES_ERR_CORRUPT_DATA;
        }
    }
    if (!have_pool || next_world != ctx->world_pool.size()) return AGES_ERR_CORRUPT_DATA;
    // Templates whose slot count differs from the saved objects (changed assets).
    for (uint32_t i = 0; i < ctx->templates.size(); ++i) {
        bool differs = false;
        for (uint32_t wi = 0; wi < ctx->worlds.size() && !differs; ++wi) {
            World* w = ctx->worlds[wi];
            for (uint32_t k = 0; w && k < w->pool.size() && !differs; ++k) {
                const Object& o = w->objects[w->pool.index_at(k)];
                differs = o.template_id == ctx->templates[i]->id && o.slot_count != ctx->templates[i]->slots.size();
            }
        }
        if (differs) rebind_template(ctx, *ctx->templates[i]);
    }
    return AGES_OK;
}

#undef READ

ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size)
{
    if (!ctx || !blob) return AGES_ERR_INVALID_ARG;
    if (ctx->world_pool.size() != 0) return AGES_ERR_STATE;
    BlobReader b;
    ages_result r = b.open(blob, blob_size, "sobj");
    if (r != AGES_OK) return r;
    if (b.schema() != AGES_SOBJ_STATE_SCHEMA) return AGES_ERR_VERSION;
    ctx->clear_state();
    r = load_chunks(ctx, b);
    if (r != AGES_OK) ctx->clear_state();  // leave the context valid and empty
    return r;
}

// ---- plugin ------------------------------------------------------------------

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out)
{
    if (!host || !out || host->size < sizeof(*host)) return AGES_ERR_INVALID_ARG;
    *out = Host(host).create<ages_plugin_ctx>(Host(host));
    return *out ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    ctx->clear_state();
    for (uint32_t i = 0; i < ctx->templates.size(); ++i)
        ctx->host.destroy(ctx->templates[i]);
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query_key(ages_plugin_ctx* ctx, const char* key, int64_t* out)
{
    if (!ctx || !key || !out) return AGES_ERR_INVALID_ARG;
    static const struct {
        const char* key;
        int64_t value;
    } kLimits[] = {
        { "max_tags", AGES_SOBJ_MAX_TAGS },
        { "max_slots", AGES_SOBJ_MAX_SLOTS },
        { "max_objects", AGES_SOBJ_MAX_OBJECTS },
        { "max_worlds", AGES_SOBJ_MAX_WORLDS },
        { "max_tag_defs", AGES_SOBJ_MAX_TAG_DEFS },
    };
    for (const auto& l : kLimits) {
        if (strcmp(l.key, key) == 0) {
            *out = l.value;
            return AGES_OK;
        }
    }
    return AGES_ERR_NOT_FOUND;
}

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "sobj", AGES_BUILD_ID, AGES_SOBJ_API_MAJOR, AGES_SOBJ_API_MINOR,
    AGES_SOBJ_STATE_SCHEMA, AGES_SOBJ_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC,
    init, shutdown, state_save, state_load, query_key, &kApi,
};

}  // namespace

AGES_PLUGIN_ENTRY(sobj) { return host_abi_major == AGES_ABI_MAJOR ? &kDesc : nullptr; }
