// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Scene queries: the front end over the spatial partition and geom_* (DESIGN
// section 5.3). Everything here is RANGE-safe: no allocation, no host calls, only
// small stack objects. The World adapter is at the bottom.
#include "query.hpp"

#include <string.h>

#include "world.hpp"

namespace ages {
namespace phys {

namespace {

constexpr Real kClipSlack = Real(1.e-2);   // cm: keeps equal-distance candidates in the walk
constexpr uint32_t kKnownFlags = AGES_PHYS_QUERY_MULTI | AGES_PHYS_QUERY_ANY | AGES_PHYS_QUERY_PROBES |
                                 AGES_PHYS_QUERY_COMPLEX | AGES_PHYS_QUERY_BACKFACES | AGES_PHYS_QUERY_MTD |
                                 AGES_PHYS_QUERY_FACE_INDEX;

bool finite(float v) { return __builtin_isfinite(v); }
bool finite(const ages_vec3& v) { return finite(v.x) && finite(v.y) && finite(v.z); }
Real min_r(Real a, Real b) { return a < b ? a : b; }
Real max_r(Real a, Real b) { return a > b ? a : b; }

bool unit_dir(const ages_vec3& v, Vec3& out)
{
    if (!finite(v)) return false;
    const float sq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (!(sq > 0.998f && sq < 1.002f)) return false;
    out = Units::dir_in(v).get_safe_normal();
    return true;
}

bool unit_quat(const ages_quat& q, Rotation3& out)
{
    if (!(finite(q.x) && finite(q.y) && finite(q.z) && finite(q.w))) return false;
    const float sq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (!(sq > 0.998f && sq < 1.002f)) return false;
    out = Units::rot_in(q);
    return true;
}

// --- one batch query -------------------------------------------------------------

struct Query {
    QueryProbe probe;
    uint32_t flags;
    uint32_t filter_mode;
    uint32_t channel;
    uint64_t object_mask;
    uint32_t ignore_mask_filter;
    uint64_t ignore_body;
};

bool parse(const QueryScene& scene, const ages_phys_query& q, Query& out)
{
    const Units& u = scene.units;
    if (q.kind < AGES_PHYS_QUERY_RAY || q.kind > AGES_PHYS_QUERY_OVERLAP) return false;
    if ((q.flags & ~kKnownFlags) != 0 || !finite(q.origin)) return false;
    if (q.filter_mode > AGES_PHYS_QUERY_MODE_OBJECTS) return false;
    if (q.filter_mode == AGES_PHYS_QUERY_MODE_CHANNEL && q.channel >= AGES_PHYS_MAX_CHANNELS) return false;

    QueryProbe& p = out.probe;
    p = QueryProbe{};
    p.kind = q.kind;
    p.tm.translation = u.vec_in(q.origin);
    p.mtd = (q.flags & AGES_PHYS_QUERY_MTD) != 0;
    p.backfaces = (q.flags & AGES_PHYS_QUERY_BACKFACES) != 0;
    if (q.kind != AGES_PHYS_QUERY_OVERLAP) {
        if (!unit_dir(q.dir, p.dir) || !finite(q.length) || q.length < 0) return false;
        p.length = u.length_in(q.length);
    }
    if (q.kind != AGES_PHYS_QUERY_RAY) {
        if (!unit_quat(q.rotation, p.tm.rotation)) return false;
        if (!finite(q.radius) || !finite(q.margin) || !finite(q.p0) || !finite(q.p1)) return false;
        switch (q.geom) {
        case AGES_PHYS_GEOM_SPHERE:
            if (!query_geom_sphere(u.length_in(q.radius), p.geom)) return false;
            break;
        case AGES_PHYS_GEOM_BOX:
            if (!query_geom_box(u.vec_in(q.p0), u.length_in(q.margin), p.geom)) return false;
            break;
        case AGES_PHYS_GEOM_CAPSULE:
            if (!query_geom_capsule(u.vec_in(q.p0), u.vec_in(q.p1), u.length_in(q.radius), p.geom)) return false;
            break;
        case AGES_PHYS_GEOM_CONVEX:
            if (!scene.convex(scene.user, q.geometry_id, p.geom)) return false;
            if (q.margin >= 0) p.geom.margin = u.length_in(q.margin);
            break;
        default:
            return false;
        }
    }
    out.flags = q.flags;
    out.filter_mode = q.filter_mode;
    out.channel = q.channel;
    out.object_mask = q.object_mask;
    out.ignore_mask_filter = q.ignore_mask_filter;
    out.ignore_body = q.ignore_body.id;
    return true;
}

enum class Response { Ignore, Touch, Block };

Response respond(const Query& q, const QueryShape& s)
{
    if (!(s.flags & AGES_PHYS_SHAPE_QUERY)) return Response::Ignore;
    if ((s.flags & AGES_PHYS_SHAPE_PROBE) && !(q.flags & AGES_PHYS_QUERY_PROBES)) return Response::Ignore;
    if (s.flags & AGES_PHYS_SHAPE_COMPLEX) {
        if (!(q.flags & AGES_PHYS_QUERY_COMPLEX)) return Response::Ignore;
    } else if ((q.flags & AGES_PHYS_QUERY_COMPLEX) && s.body_has_complex) {
        return Response::Ignore;
    }
    if (s.mask_filter & q.ignore_mask_filter) return Response::Ignore;
    if (q.ignore_body != AGES_NULL_ID && s.body.id == q.ignore_body) return Response::Ignore;
    if (q.filter_mode == AGES_PHYS_QUERY_MODE_OBJECTS) {
        return s.channel < 64 && ((q.object_mask >> s.channel) & 1) ? Response::Block : Response::Ignore;
    }
    if ((s.block_mask >> q.channel) & 1) return Response::Block;
    return (s.overlap_mask >> q.channel) & 1 ? Response::Touch : Response::Ignore;
}

// Hit order: distance, then body id (slot), then shape. Overlaps ignore distance.
struct Key {
    float distance;
    uint32_t slot;
    uint32_t shape;
};
bool less(const Key& a, const Key& b)
{
    if (a.distance != b.distance) return a.distance < b.distance;
    if (a.slot != b.slot) return a.slot < b.slot;
    return a.shape < b.shape;
}

// The best `capacity` hits of one query, kept sorted in the host's slice, plus the
// closest blocking hit of a ray or sweep.
struct Collector {
    uint8_t* slice;
    uint32_t stride;
    uint32_t capacity;
    uint32_t kept = 0;
    bool dropped = false;
    float min_dropped = 0;
    bool has_block = false;
    Key block_key = {};
    ages_phys_hit block = {};
    bool order_by_distance = true;

    ages_phys_hit read(uint32_t i) const
    {
        ages_phys_hit h;
        memcpy(&h, slice + size_t(i) * stride, sizeof(h));
        return h;
    }
    void write(uint32_t i, const ages_phys_hit& h) { memcpy(slice + size_t(i) * stride, &h, sizeof(h)); }
    Key key_of(const ages_phys_hit& h) const
    {
        return Key{order_by_distance ? h.distance : 0.0f, uint32_t(h.body.id) - 1u, h.shape};
    }
    void drop(float distance)
    {
        if (!dropped || distance < min_dropped) min_dropped = distance;
        dropped = true;
    }

    void add(const ages_phys_hit& h)
    {
        const Key key = key_of(h);
        uint32_t lo = 0, hi = kept;
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2;
            if (less(key_of(read(mid)), key)) lo = mid + 1;
            else hi = mid;
        }
        if (lo == capacity) {
            drop(h.distance);
            return;
        }
        if (kept == capacity) {
            drop(read(capacity - 1).distance);
            --kept;
        }
        for (uint32_t i = kept; i > lo; --i) write(i, read(i - 1));
        write(lo, h);
        ++kept;
    }

    bool offer_block(const ages_phys_hit& h)
    {
        const Key key = key_of(h);
        if (has_block && !less(key, block_key)) return false;
        has_block = true;
        block_key = key;
        block = h;
        while (kept && read(kept - 1).distance > h.distance) --kept;
        return true;
    }

    // Appends the blocking hit and returns the count word.
    uint32_t finish()
    {
        bool truncated = dropped && (!has_block || min_dropped <= block.distance);
        if (has_block) {
            if (kept < capacity) write(kept++, block);
            else truncated = true;
        }
        return kept | (truncated ? AGES_PHYS_COUNT_TRUNCATED : 0u);
    }
};

ages_phys_hit make_hit(const QueryScene& scene, const Query& q, const QueryShape& s, const CandidateHit& c,
                       bool blocking)
{
    const Units& u = scene.units;
    ages_phys_hit h = {};
    h.body = s.body;
    h.shape = s.shape_index;
    h.face = (q.flags & AGES_PHYS_QUERY_FACE_INDEX) && c.face_index >= 0 ? uint32_t(c.face_index)
                                                                           : AGES_PHYS_INDEX_NONE;
    h.position = u.vec_out(c.position);
    h.distance = u.length_out(c.distance);
    h.normal = Units::dir_out(c.normal);
    h.flags = (blocking ? AGES_PHYS_HIT_BLOCKING : 0u) | (c.initial ? AGES_PHYS_HIT_INITIAL_OVERLAP : 0u) |
              ((s.flags & AGES_PHYS_SHAPE_PROBE) ? AGES_PHYS_HIT_PROBE : 0u);
    h.shape_user = s.shape_user;
    return h;
}

uint32_t run_one(const QueryScene& scene, const Query& q, uint8_t* slice, uint32_t stride, uint32_t capacity)
{
    const bool overlap = q.probe.kind == AGES_PHYS_QUERY_OVERLAP;
    const bool any = (q.flags & AGES_PHYS_QUERY_ANY) != 0;
    const bool multi = (q.flags & AGES_PHYS_QUERY_MULTI) != 0;

    Collector out;
    out.slice = slice;
    out.stride = stride;
    out.capacity = capacity;
    out.order_by_distance = !overlap;

    query_walk(scene, q.probe, [&](uint64_t user_data, Real* length) -> bool {
        return query_shapes(scene, user_data, [&](const QueryShape& s) -> bool {
            const Response response = respond(q, s);
            if (response == Response::Ignore) return true;
            const bool blocking = response == Response::Block;
            if (!blocking && (any || (!overlap && !multi))) return true;
            CandidateHit c;
            if (!query_narrow(q.probe, s, q.probe.length, c)) return true;
            const ages_phys_hit h = make_hit(scene, q, s, c, blocking);
            if (any) {
                out.offer_block(h);
                return false;
            }
            if (overlap) {
                out.add(h);
            } else if (!blocking) {
                if (!out.has_block || h.distance <= out.block.distance) out.add(h);
            } else if (out.offer_block(h)) {
                *length = min_r(*length, max_r(c.distance, 0) + kClipSlack);
            }
            return true;
        });
    });
    return out.finish();
}

}  // namespace

bool query_geom_sphere(Real radius, GeomRef& out)
{
    if (!(radius > 0)) return false;
    out = GeomRef{};
    out.type = GeomType::Sphere;
    out.radius = radius;
    return true;
}

bool query_geom_box(const Vec3& half, Real margin, GeomRef& out)
{
    if (!(half.x > 0 && half.y > 0 && half.z > 0)) return false;
    const Real m = max_r(0, min_r(margin, min_r(half.x, min_r(half.y, half.z))));
    out = GeomRef{};
    out.type = GeomType::Box;
    out.margin = m;
    out.p1 = half - Vec3(m, m, m);
    out.p0 = -out.p1;
    return true;
}

bool query_geom_capsule(const Vec3& x0, const Vec3& x1, Real radius, GeomRef& out)
{
    if (!(radius > 0)) return false;
    out = GeomRef{};
    out.type = GeomType::Capsule;
    out.p0 = x0;
    out.p1 = x1;
    out.radius = radius;
    return true;
}

bool query_narrow(const QueryProbe& probe, const QueryShape& shape, Real length, CandidateHit& out)
{
    out = CandidateHit{};
    out.face_index = kIndexNone;
    const RigidTransform3& tm = shape.world_tm;

    if (probe.kind == AGES_PHYS_QUERY_RAY) {
        GeomRef g = shape.geom;
        if (probe.backfaces) g.flags &= uint8_t(~kGeomFlagCullBackfaceRays);
        RayHit hit = {};
        if (!geom_raycast(g, tm.inverse_transform_position_no_scale(probe.tm.translation),
                          tm.rotation.unrotate_vector(probe.dir), length, 0, hit)) {
            return false;
        }
        out.initial = !(hit.time > 0);
        out.distance = out.initial ? 0 : hit.time;
        out.position = out.initial ? probe.tm.translation : tm.transform_position_no_scale(hit.position);
        out.normal = tm.rotation.rotate_vector(hit.normal);
        if (out.initial) out.normal = -probe.dir;
        out.face_normal = out.normal;
        out.face_index = hit.face_index;
        return true;
    }

    if (probe.kind == AGES_PHYS_QUERY_SWEEP && probe.length > 0) {
        SweepHit hit = {};
        hit.face_index = kIndexNone;
        if (!geom_sweep(shape.geom, tm, probe.geom, probe.tm, probe.dir, length, 0, probe.mtd, hit)) return false;
        out.initial = !(hit.time > 0);
        out.face_index = hit.face_index;
        out.position = hit.position;
        out.normal = hit.normal;
        out.face_normal = hit.face_normal;
        out.distance = hit.time;
        if (out.initial) {
            out.depth = probe.mtd ? max_r(-hit.time, 0) : 0;
            out.distance = -out.depth;
            if (!probe.mtd) {
                out.position = probe.tm.translation;
                out.normal = -probe.dir;
                out.face_normal = out.normal;
            }
        }
        return true;
    }

    // Overlaps, and sweeps of length zero.
    MTDInfo mtd = {};
    if (!geom_overlap(shape.geom, tm, probe.geom, probe.tm, 0, probe.mtd ? &mtd : nullptr)) return false;
    out.initial = true;
    out.position = probe.tm.translation;
    if (probe.mtd) {
        out.depth = max_r(mtd.penetration, 0);
        out.distance = -out.depth;
        out.normal = mtd.normal;
        out.face_normal = mtd.normal;
    }
    return true;
}

ages_result query_run(const QueryScene& scene, const ages_phys_query_batch* batch, uint32_t begin, uint32_t end)
{
    if (!batch || begin > end) return AGES_ERR_INVALID_ARG;
    if (begin == end) return AGES_OK;
    const uint32_t cap = batch->per_query_capacity;
    if (!batch->queries.data || batch->queries.stride < sizeof(ages_phys_query) || end > batch->queries.count ||
        !batch->counts.data || batch->counts.stride < sizeof(uint32_t) || end > batch->counts.count ||
        !batch->hits.data || batch->hits.stride < sizeof(ages_phys_hit) || cap == 0 ||
        cap >= AGES_PHYS_COUNT_TRUNCATED || uint64_t(end) * cap > batch->hits.count) {
        return AGES_ERR_INVALID_ARG;
    }
    ages_result result = AGES_OK;
    for (uint32_t i = begin; i < end; ++i) {
        ages_phys_query raw;
        memcpy(&raw, static_cast<const uint8_t*>(batch->queries.data) + size_t(i) * batch->queries.stride,
               sizeof(raw));
        uint32_t count = 0;
        Query q;
        if (parse(scene, raw, q)) {
            uint8_t* slice = static_cast<uint8_t*>(batch->hits.data) + size_t(i) * cap * batch->hits.stride;
            const uint32_t limit = raw.max_hits && raw.max_hits < cap ? raw.max_hits : cap;
            count = run_one(scene, q, slice, batch->hits.stride, limit);
        } else if (result == AGES_OK) {
            result = AGES_ERR_INVALID_ARG;
        }
        memcpy(static_cast<uint8_t*>(batch->counts.data) + size_t(i) * batch->counts.stride, &count, sizeof(count));
    }
    return result;
}

// --- World adapter ---------------------------------------------------------------

namespace {

const World& as_world(const void* user) { return *static_cast<const World*>(user); }

uint32_t world_shape_count(const void* user, uint64_t user_data)
{
    const World& w = as_world(user);
    const uint32_t slot = uint32_t(user_data);
    return w.is_disabled(slot) ? 0 : w.body_config[slot].shape_count;
}

bool world_shape(const void* user, uint64_t user_data, uint32_t index, QueryShape& out)
{
    const World& w = as_world(user);
    const uint32_t slot = uint32_t(user_data);
    const BodyConfig& body = w.body_config[slot];
    const Shape& shape = body.shapes[index];
    if (!(shape.def.flags & AGES_PHYS_SHAPE_QUERY)) return false;
    out.geom = shape.geom;
    out.world_tm = shape.local * w.actor_transform(slot);
    out.block_mask = shape.def.filter.block_mask;
    out.overlap_mask = shape.def.filter.overlap_mask;
    out.channel = shape.def.filter.channel;
    out.mask_filter = shape.def.filter.mask_filter;
    out.flags = shape.def.flags;
    out.shape_index = index;
    out.body = w.handle_of(slot);
    out.shape_user = shape.def.user;
    out.body_user = body.user;
    out.body_type = body.type;
    out.walkable_slope_cos = float(shape.def.walkable_slope_cos);
    out.body_has_complex = (w.body_mass[slot].shape_flags & AGES_PHYS_SHAPE_COMPLEX) != 0;
    return true;
}

bool world_convex(const void* user, uint64_t geometry_id, GeomRef& out)
{
    const GeometryRecord* record = geometry_find(*as_world(user).ctx, geometry_id);
    if (!record || record->asset.type != GeomType::Convex) return false;
    out = GeomRef{};
    out.type = GeomType::Convex;
    out.flags = record->asset.geom_flags;
    out.data = record->asset.data;
    out.margin = record->asset.margin;
    return true;
}

uint32_t world_surface(const void* user, uint64_t user_data, uint32_t shape_index, int32_t face_index)
{
    const World& w = as_world(user);
    const Shape& shape = w.body_config[uint32_t(user_data)].shapes[shape_index];
    return w.ctx->material_of(shape, face_index).surface_type;
}

}  // namespace

bool query_scene_of(const World& world, QueryScene& out)
{
    if (!world.ctx) return false;
    out.partition = &world.partition;
    out.user = &world;
    out.units = world.ctx->units;
    out.space = &world.ctx->host.space();
    out.shape_count = world_shape_count;
    out.shape = world_shape;
    out.convex = world_convex;
    out.surface = world_surface;
    return true;
}

ages_result query_range(const World& world, const ages_phys_query_batch* batch, uint32_t begin, uint32_t end)
{
    QueryScene scene;
    if (!query_scene_of(world, scene)) return AGES_ERR_INVALID_HANDLE;
    return query_run(scene, batch, begin, end);
}

}  // namespace phys
}  // namespace ages
