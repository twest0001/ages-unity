// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Worlds: entity table, spatial hash, team attitudes, tags, and the world_*
// functions of seam.hpp.

#include "world.hpp"

#include <stddef.h>

namespace ages {
namespace envq {

namespace {

constexpr int32_t kCellLimit = (1 << 20) - 1;

bool finite3(ages_vec3 v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

bool finite4(ages_quat q)
{
    return __builtin_isfinite(q.x) && __builtin_isfinite(q.y) && __builtin_isfinite(q.z) && __builtin_isfinite(q.w);
}

int32_t cell_coord(float v, float cell_size)
{
    const float f = __builtin_floorf(v / cell_size);
    if (!(f > static_cast<float>(-kCellLimit))) return -kCellLimit;
    if (f > static_cast<float>(kCellLimit)) return kCellLimit;
    return static_cast<int32_t>(f);
}

uint64_t cell_key(int32_t x, int32_t y, int32_t z)
{
    const int64_t bias = 1 << 20;
    return (uint64_t(x + bias) << 42) | (uint64_t(y + bias) << 21) | uint64_t(z + bias);
}

// Heap sort (deterministic, in place, no allocation).
template <class T, class Less>
void sift_down(T* a, uint32_t i, uint32_t n, const Less& less)
{
    for (;;) {
        uint32_t c = i * 2 + 1;
        if (c >= n) return;
        if (c + 1 < n && less(a[c], a[c + 1])) ++c;
        if (!less(a[i], a[c])) return;
        const T t = a[i];
        a[i] = a[c];
        a[c] = t;
        i = c;
    }
}

template <class T, class Less>
void heap_sort(T* a, uint32_t n, const Less& less)
{
    for (uint32_t i = n / 2; i-- > 0;) sift_down(a, i, n, less);
    for (uint32_t end = n; end > 1; --end) {
        const T t = a[0];
        a[0] = a[end - 1];
        a[end - 1] = t;
        sift_down(a, 0, end - 1, less);
    }
}

// Keeps the `cap` smallest ids seen, as a max-heap, then sorts them.
struct SmallestIds {
    uint64_t* ids;
    uint32_t cap;
    uint32_t count = 0;
    uint32_t total = 0;

    void add(uint64_t id)
    {
        ++total;
        if (cap == 0) return;
        if (count < cap) {
            uint32_t i = count++;
            while (i > 0 && ids[(i - 1) / 2] < id) {
                ids[i] = ids[(i - 1) / 2];
                i = (i - 1) / 2;
            }
            ids[i] = id;
        } else if (id < ids[0]) {
            ids[0] = id;
            sift_down(ids, 0, count, [](uint64_t a, uint64_t b) { return a < b; });
        }
    }
    void finish()
    {
        heap_sort(ids, count, [](uint64_t a, uint64_t b) { return a < b; });
    }
};

bool grid_less(const GridEntry& a, const GridEntry& b)
{
    return a.cell != b.cell ? a.cell < b.cell : a.index < b.index;
}

}  // namespace

uint32_t World::lower_bound(uint64_t id) const
{
    uint32_t lo = 0, hi = entities.size();
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (entities[mid].id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

bool World::rebuild_grid()
{
    if (!grid.resize(entities.size())) {
        grid.clear();  // queries fall back to a full scan
        return false;
    }
    for (uint32_t i = 0; i < entities.size(); ++i) {
        const ages_vec3 p = entities[i].pos;
        grid[i] = { cell_key(cell_coord(p.x, desc.cell_size), cell_coord(p.y, desc.cell_size),
                             cell_coord(p.z, desc.cell_size)),
                    i, 0 };
    }
    heap_sort(grid.data(), grid.size(), grid_less);
    return true;
}

ages_result world_resolve_desc(const ages_envq_world_desc& in, const Space& space, ages_envq_world_desc* out)
{
    if (in.size < sizeof(ages_envq_world_desc)) return AGES_ERR_INVALID_ARG;
    if (in.version != AGES_ENVQ_WORLD_DESC_VERSION) return AGES_ERR_VERSION;
    const float checks[] = { in.cell_size,       in.perception_aging_rate,    in.speed_of_sound,
                             in.high_importance_distance, in.max_query_importance, in.sight_limit_query_importance };
    for (float f : checks)
        if (!__builtin_isfinite(f) || f < 0.0f) return AGES_ERR_INVALID_ARG;
    if (!(in.cell_size > 1e-6f)) return AGES_ERR_INVALID_ARG;
    ages_envq_world_desc d = in;
    d.size = sizeof(d);
    d._pad0 = 0;
    if (d.perception_aging_rate == 0.0f) d.perception_aging_rate = 0.3f;
    if (d.max_los_per_update == 0) d.max_los_per_update = 10;
    if (d.high_importance_distance == 0.0f) d.high_importance_distance = space.units.cm(300.0f);
    if (d.max_query_importance == 0.0f) d.max_query_importance = 60.0f;
    if (d.sight_limit_query_importance == 0.0f) d.sight_limit_query_importance = 10.0f;
    *out = d;
    return AGES_OK;
}

ages_result world_entities_upsert(World& world, const ages_envq_entity_desc* rows, uint32_t count)
{
    if (count > AGES_ENVQ_MAX_ENTITIES) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_envq_entity_desc& d = rows[i];
        if (d.id == 0 || d.team > 255 || d.tags.count > AGES_TAG_SET_MAX || !finite3(d.pos) || !finite4(d.rot)
            || !finite3(d.velocity) || !finite3(d.sight_offset)
            || (d.flags & ~(AGES_ENVQ_ENTITY_SIGHT_TARGET | AGES_ENVQ_ENTITY_HOST_VISIBILITY)) != 0)
            return AGES_ERR_INVALID_ARG;
    }
    const uint32_t old = world.entities.size();
    // New ids, each once, ascending; later rows win.
    Array<uint64_t> fresh(world.host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t at = world.lower_bound(rows[i].id);
        if (at < old && world.entities[at].id == rows[i].id) continue;
        if (!fresh.push(rows[i].id)) return AGES_ERR_OUT_OF_MEMORY;
    }
    heap_sort(fresh.data(), fresh.size(), [](uint64_t a, uint64_t b) { return a < b; });
    uint32_t unique = 0;
    for (uint32_t i = 0; i < fresh.size(); ++i)
        if (i == 0 || fresh[i] != fresh[i - 1]) fresh[unique++] = fresh[i];
    if (old + uint64_t(unique) > AGES_ENVQ_MAX_ENTITIES) return AGES_ERR_INVALID_ARG;
    // Reserve everything before touching the table.
    if (!world.entities.reserve(old + unique) || !world.grid.reserve(old + unique)
        || !world.entities.resize(old + unique))
        return AGES_ERR_OUT_OF_MEMORY;
    // Merge from the back.
    uint32_t a = old, b = unique;
    for (uint32_t w = old + unique; b > 0;) {
        --w;
        if (a > 0 && world.entities[a - 1].id > fresh[b - 1]) {
            world.entities[w] = world.entities[--a];
        } else {
            Entity e = {};
            e.id = fresh[--b];
            world.entities[w] = e;
        }
    }
    for (uint32_t i = 0; i < count; ++i) {
        const ages_envq_entity_desc& d = rows[i];
        Entity& e = world.entities[world.lower_bound(d.id)];
        e.id = d.id;
        e.pos = d.pos;
        e.team = d.team;
        e.rot = dmath::quat_normalize(d.rot);
        e.velocity = d.velocity;
        e.flags = d.flags;
        e.sight_offset = d.sight_offset;
        e.category = d.category;
        e.tags = d.tags;
        for (uint32_t t = d.tags.count; t < AGES_TAG_SET_MAX; ++t) e.tags.ids[t] = 0;
    }
    world.rebuild_grid();
    return AGES_OK;
}

ages_result world_entities_remove(World& world, const uint64_t* ids, uint32_t count, Array<uint64_t>* out_removed)
{
    if (count > AGES_ENVQ_MAX_ENTITIES) return AGES_ERR_INVALID_ARG;
    out_removed->clear();
    if (!out_removed->reserve(count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t at = world.lower_bound(ids[i]);
        if (at < world.entities.size() && world.entities[at].id == ids[i]) out_removed->push(ids[i]);
    }
    heap_sort(out_removed->data(), out_removed->size(), [](uint64_t a, uint64_t b) { return a < b; });
    uint32_t unique = 0;
    for (uint32_t i = 0; i < out_removed->size(); ++i)
        if (i == 0 || (*out_removed)[i] != (*out_removed)[i - 1]) (*out_removed)[unique++] = (*out_removed)[i];
    out_removed->resize(unique);
    if (unique == 0) return AGES_OK;
    uint32_t w = 0, r = 0;
    for (uint32_t i = 0; i < world.entities.size(); ++i) {
        if (r < unique && world.entities[i].id == (*out_removed)[r]) {
            ++r;
            continue;
        }
        world.entities[w++] = world.entities[i];
    }
    world.entities.resize(w);
    world.rebuild_grid();
    return AGES_OK;
}

ages_result world_entities_set_motion(World& world, const ages_envq_entity_motion* rows, uint32_t count)
{
    if (count > AGES_ENVQ_MAX_ENTITIES) return AGES_ERR_INVALID_ARG;
    ages_result first = AGES_OK;
    bool moved = false;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_envq_entity_motion& m = rows[i];
        if (!finite3(m.pos) || !finite4(m.rot) || !finite3(m.velocity)) {
            if (first == AGES_OK) first = AGES_ERR_INVALID_ARG;
            continue;
        }
        const uint32_t at = world.lower_bound(m.id);
        if (at >= world.entities.size() || world.entities[at].id != m.id) continue;
        Entity& e = world.entities[at];
        e.pos = m.pos;
        e.rot = dmath::quat_normalize(m.rot);
        e.velocity = m.velocity;
        moved = true;
    }
    if (moved) world.rebuild_grid();
    return first;
}

ages_result world_attitudes_set(World& world, const ages_envq_attitude* rows, uint32_t count)
{
    if (count > 65536u) return AGES_ERR_INVALID_ARG;
    Array<AttitudeRec> next(world.host);
    for (uint32_t i = 0; i < count; ++i) {
        const ages_envq_attitude& r = rows[i];
        // 0..2: friendly, neutral, hostile (ETeamAttitude, ages_envq_defs.h).
        if (r.team_a > 255 || r.team_b > 255 || r.attitude < 0 || r.attitude > 2) return AGES_ERR_INVALID_ARG;
        const AttitudeRec rec = { (r.team_a << 8) | r.team_b, r.attitude };
        uint32_t lo = 0, hi = next.size();
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2;
            if (next[mid].pair < rec.pair) lo = mid + 1;
            else hi = mid;
        }
        if (lo < next.size() && next[lo].pair == rec.pair) next[lo] = rec;  // the last row wins
        else if (!next.insert(lo, rec)) return AGES_ERR_OUT_OF_MEMORY;
    }
    world.attitudes.swap(next);
    return AGES_OK;
}

ages_result world_tags_define(World& world, const ages_envq_tag_def* defs, uint32_t count)
{
    static_assert(sizeof(TagDef) == sizeof(ages_envq_tag_def) && offsetof(TagDef, parent_id) == 4, "tag def layout");
    if (count > 65536u) return AGES_ERR_INVALID_ARG;
    return world.tags.define(reinterpret_cast<const TagDef*>(defs), count);
}

// ---- seam --------------------------------------------------------------------

Host world_host(const World& world) { return world.host; }
const ages_envq_world_desc& world_desc(const World& world) { return world.desc; }
uint32_t world_entity_count(const World& world) { return world.entities.size(); }
const Entity* world_entity_at(const World& world, uint32_t index)
{
    return index < world.entities.size() ? &world.entities[index] : nullptr;
}
const Entity* world_entity_find(const World& world, uint64_t id)
{
    const uint32_t at = world.lower_bound(id);
    return at < world.entities.size() && world.entities[at].id == id ? &world.entities[at] : nullptr;
}

uint32_t world_entities_in_radius(const World& world, ages_vec3 center, float radius, uint64_t* out_ids,
                                  uint32_t capacity)
{
    SmallestIds out = { out_ids, out_ids ? capacity : 0 };
    const uint32_t n = world.entities.size();
    const bool all = radius < 0.0f;
    const float r2 = radius * radius;
    int32_t lo[3] = {}, hi[3] = {};
    bool use_grid = !all && world.grid.size() == n && finite3(center) && __builtin_isfinite(radius);
    if (use_grid) {
        const float c[3] = { center.x, center.y, center.z };
        uint64_t cells = 1;
        for (int k = 0; k < 3; ++k) {
            lo[k] = cell_coord(c[k] - radius, world.desc.cell_size);
            hi[k] = cell_coord(c[k] + radius, world.desc.cell_size);
        }
        // With many columns for few entities a plain scan is cheaper.
        for (int k = 0; k < 2; ++k) cells *= uint64_t(hi[k] - lo[k]) + 1;
        use_grid = cells <= uint64_t(n) / 4 + 1;
    }
    if (!use_grid) {
        for (uint32_t i = 0; i < n; ++i)
            if (all || dmath::distance_sq(world.entities[i].pos, center) <= r2) out.add(world.entities[i].id);
    } else {
        for (int32_t x = lo[0]; x <= hi[0]; ++x) {
            for (int32_t y = lo[1]; y <= hi[1]; ++y) {
                // One column is a contiguous key range.
                const uint64_t first = cell_key(x, y, lo[2]), last = cell_key(x, y, hi[2]);
                uint32_t a = 0, b = n;
                while (a < b) {
                    const uint32_t mid = (a + b) / 2;
                    if (world.grid[mid].cell < first) a = mid + 1;
                    else b = mid;
                }
                for (; a < n && world.grid[a].cell <= last; ++a) {
                    const Entity& e = world.entities[world.grid[a].index];
                    if (dmath::distance_sq(e.pos, center) <= r2) out.add(e.id);
                }
            }
        }
    }
    out.finish();
    return out.total;
}

int32_t world_attitude(const World& world, uint32_t team_a, uint32_t team_b)
{
    if (team_a <= 255 && team_b <= 255) {
        const uint32_t pair = (team_a << 8) | team_b;
        uint32_t lo = 0, hi = world.attitudes.size();
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2;
            if (world.attitudes[mid].pair < pair) lo = mid + 1;
            else hi = mid;
        }
        if (lo < world.attitudes.size() && world.attitudes[lo].pair == pair) return world.attitudes[lo].attitude;
    }
    // The 5.9 default solver: equal ids are friendly (255 "no team" included), else hostile.
    return team_a == team_b ? 0 : 2;
}

Perception* world_perception(const World& world) { return world.perception; }

}  // namespace envq
}  // namespace ages
