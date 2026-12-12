// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Data/PCGSpatialData.cpp, PCGBasePointData.cpp,
//   PCGLandscapeData.cpp, PCGSplineData.cpp, PCGSplineStruct.cpp, PCGVolumeData.cpp, PCGUnionData.cpp,
//   PCGIntersectionData.cpp, PCGDifferenceData.cpp, PCGProjectionData.cpp, Private/Grid/PCGLandscapeCache.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/data/spatial.hpp"

#include "epic/data/point_index.hpp"
#include "epic/random/random.hpp"

namespace ages {
namespace pcg {

double default_seed_quantum(const ages_space& space)
{
    const double mpu = space.meters_per_unit > 0 ? double(space.meters_per_unit) : 1.0;
    return kSeedQuantumMeters / mpu;
}

bool AttrRow::apply(AttrTable& table, uint32_t row, const Frame& frame) const
{
    for (uint32_t i = 0; i < items.size(); ++i) {
        int32_t col = table.find(items[i].name_id);
        if (col < 0) col = table.create(items[i].name_id, items[i].value.type, value_default(items[i].value.type));
        if (col < 0) return false;
        Value v;
        if (!value_convert(items[i].value, table.column(uint32_t(col)).type, frame, &v)) continue;
        if (!table.set(col, row, v, frame)) return false;
    }
    // A column holding one value for every row would hand it to this row too.
    for (uint32_t c = 0; c < table.column_count(); ++c) {
        if (find(table.column(c).name_id) >= 0) continue;
        if (!table.set(int32_t(c), row, value_default(table.column(c).type), frame)) return false;
    }
    return true;
}

bool attr_row_merge(AttrRow& into, const AttrRow& other, uint32_t op, const Frame& frame)
{
    for (uint32_t i = 0; i < other.items.size(); ++i) {
        const uint32_t name = other.items[i].name_id;
        const int32_t at = into.find(name);
        if (at < 0) {
            if (!into.items.push(other.items[i])) return false;
            continue;
        }
        Value& a = into.items[uint32_t(at)].value;
        Value b;
        if (!value_convert(other.items[i].value, a.type, frame, &b)) continue;
        if (op == AGES_PCG_MDOP_SOURCE_VALUE) continue;
        if (op == AGES_PCG_MDOP_TARGET_VALUE) {
            a = b;
            continue;
        }
        const bool integral = a.type == AGES_PCG_ATTR_I32 || a.type == AGES_PCG_ATTR_I64;
        const bool real = a.type == AGES_PCG_ATTR_F32 || a.type == AGES_PCG_ATTR_F64 || attr_type_vector(a.type);
        if (!integral && !real) continue;  // not interpolable: keep the source
        const uint32_t n = attr_type_vector(a.type) ? attr_vector_width(a.type) : 1;
        for (uint32_t c = 0; c < n; ++c) {
            double x = integral ? double(a.i) : a.d[c];
            const double y = integral ? double(b.i) : b.d[c];
            switch (op) {
            case AGES_PCG_MDOP_MIN: x = dmin(x, y); break;
            case AGES_PCG_MDOP_MAX: x = dmax(x, y); break;
            case AGES_PCG_MDOP_SUB: x -= y; break;
            case AGES_PCG_MDOP_ADD: x += y; break;
            case AGES_PCG_MDOP_MUL: x *= y; break;
            case AGES_PCG_MDOP_DIV: x = y != 0 ? x / y : x; break;
            default: break;
            }
            if (integral) a.i = to_i64(x);
            else a.d[c] = x;
        }
    }
    return true;
}

namespace {

// Every column of one element row.
bool row_from_table(const AttrTable& t, uint32_t row, AttrRow* out)
{
    if (!out) return true;
    for (uint32_t i = 0; i < t.column_count(); ++i)
        if (!out->set(t.column(i).name_id, t.get(int32_t(i), row))) return false;
    return true;
}

// Interpolation between two element rows (curves, heightfield-style data).
bool row_lerp(const AttrTable& t, uint32_t a, uint32_t b, double f, AttrRow* out)
{
    if (!out) return true;
    for (uint32_t i = 0; i < t.column_count(); ++i) {
        const Value x = t.get(int32_t(i), a), y = t.get(int32_t(i), b);
        Value v = f < 0.5 ? x : y;
        if (x.type == AGES_PCG_ATTR_F32 || x.type == AGES_PCG_ATTR_F64) {
            v = x;
            v.d[0] = dlerp(x.d[0], y.d[0], f);
        } else if (attr_type_vector(x.type)) {
            v = x;
            for (uint32_t c = 0; c < attr_vector_width(x.type); ++c) v.d[c] = dlerp(x.d[c], y.d[c], f);
        }
        if (!out->set(t.column(i).name_id, v)) return false;
    }
    return true;
}

Point query_point(const Xform& query, const Box& local, float density)
{
    Point p = default_point();
    p.transform = query;
    if (box_valid(local)) {
        p.bounds_min = local.min;
        p.bounds_max = local.max;
    }
    p.density = density;
    return p;
}

/* ---- points ------------------------------------------------------------------ */
bool sample_points(const PointData* d, const Xform& query, const Box& local, const ProjectionFlags& flags, Point* out,
                   AttrRow* attrs)
{
    const PointIndex* index = point_index(d);
    if (!index) return false;
    const Frame& frame = d->frame;
    const bool in_volume = box_valid(local) && length_sq(local.max - local.min) > 0;
    const Box world = in_volume ? box_transform(local, query) : box(query.pos, query.pos);

    ages::Array<uint32_t> hits(d->host, AGES_MEM_TEMP);
    ages::Array<Contribution> contributions(d->host, AGES_MEM_TEMP);
    if (!index->query(frame.to_h(world), hits)) return false;
    PointArray local_points;  // canonical copies of the candidates
    local_points.init(d->host);
    for (uint32_t i = 0; i < hits.size(); ++i) {
        const Point p = point_to_c(frame, d->points.get(hits[i]));
        const double value =
            in_volume ? volume_overlap(p, local, query) : inverse_euclidean_distance(p, query.pos);
        if (!(value > 0)) continue;
        if (!local_points.push(p) || !contributions.push(Contribution{local_points.size() - 1, value})) return false;
    }
    uint32_t strongest = 0;
    if (!blend_contributions(local_points, contributions.data(), contributions.size(), query, in_volume, flags, out,
                             &strongest))
        return false;
    out->seed = d->points.size() ? local_points.seed.get(strongest) : 0;
    if (!attrs || d->elements.column_count() == 0) return true;

    // Weighted attributes; values that don't interpolate come from the strongest point.
    ages::Array<uint32_t> source(d->host, AGES_MEM_TEMP);
    double sum = 0;
    for (uint32_t i = 0; i < hits.size(); ++i) {
        const Point p = point_to_c(frame, d->points.get(hits[i]));
        const double value =
            in_volume ? volume_overlap(p, local, query) : inverse_euclidean_distance(p, query.pos);
        if (value > 0) {
            if (!source.push(hits[i])) return false;
            sum += value;
        }
    }
    const AttrTable& t = d->elements;
    for (uint32_t c = 0; c < t.column_count(); ++c) {
        Value v = t.get(int32_t(c), source[strongest]);
        const bool real = v.type == AGES_PCG_ATTR_F32 || v.type == AGES_PCG_ATTR_F64 || attr_type_vector(v.type);
        const bool integral = v.type == AGES_PCG_ATTR_I32 || v.type == AGES_PCG_ATTR_I64;
        if (source.size() > 1 && (real || integral)) {
            const uint32_t n = attr_type_vector(v.type) ? attr_vector_width(v.type) : 1;
            double acc[4] = {};
            for (uint32_t i = 0; i < source.size(); ++i) {
                const Value x = t.get(int32_t(c), source[i]);
                const double w = contributions[i].value / sum;
                for (uint32_t k = 0; k < n; ++k) acc[k] += (integral ? double(x.i) : x.d[k]) * w;
            }
            if (integral) v.i = to_i64(acc[0] < 0 ? -dfloor(0.5 - acc[0]) : dfloor(acc[0] + 0.5));
            else
                for (uint32_t k = 0; k < n; ++k) v.d[k] = acc[k];
        }
        if (!attrs->set(t.column(c).name_id, v)) return false;
    }
    return true;
}

/* ---- heightfields ------------------------------------------------------------ */
bool project_heightfield(const HeightfieldData* h, const Xform& query, const ProjectionFlags& flags, Point* out,
                         AttrRow* attrs)
{
    const Vec3 local = xpoint_inverse(h->transform, query.pos);
    double height;
    Vec3 normal;
    if (!heightfield_at(h, local.x, local.y, &height, &normal, attrs)) return false;
    const Vec3 world = xpoint(h->transform, v3(local.x, local.y, height));
    *out = default_point();
    out->density = 1.0f;
    out->transform.pos = flags.positions ? world : query.pos;
    if (flags.rotations) {
        // Surface frame, keeping the query's twist about up (points don't spin).
        Quat q = query.rot;
        const double len = dsqrt(q.x * q.x + q.y * q.y + q.z * q.z);
        Quat twist = quat_identity();
        if (len > 1e-8) {
            const double angle = 2.0 * double(ages::dmath::atan2(float(len), float(q.w)));
            const double z = angle * q.z / len;  // rotation vector, up component
            twist = qaxis_angle(v3(0, 0, 1), z * (180.0 / kPiD));
        }
        out->transform.rot = qnormalize(qmul(surface_rotation(normal), twist));
    } else {
        out->transform.rot = query.rot;
    }
    out->transform.scale = flags.scales ? v3(1, 1, 1) : query.scale;
    const Vec3 half = v3(h->sx * 0.5, h->sy * 0.5, dmin(h->sx, h->sy) * 0.5) * vabs(h->transform.scale);
    out->bounds_min = -half;
    out->bounds_max = half;
    out->seed = seed_from_position(world, h->seed_quantum);
    return true;
}

bool sample_heightfield(const HeightfieldData* h, const Xform& query, const Box& local, Point* out, AttrRow* attrs)
{
    Point surface;
    const ProjectionFlags flags;
    if (!project_heightfield(h, query, flags, &surface, attrs)) return false;
    const Box world = box_valid(local) ? box_transform(local, query) : box(query.pos, query.pos);
    const double z = surface.transform.pos.z;
    if (z < world.min.z - kKindaSmall || z > world.max.z + kKindaSmall) return false;
    *out = query_point(query, local, 1.0f);
    out->seed = surface.seed;
    return true;
}

/* ---- splines ----------------------------------------------------------------- */
}  // namespace

bool spline_attributes(const SplineData* s, double key, AttrRow* attrs)
{
    if (!attrs || s->control.empty()) return true;
    const uint32_t n = s->control.size();
    uint32_t a = uint32_t(dclamp(dfloor(key), 0, double(n - 1)));
    const uint32_t b = s->closed ? (a + 1) % n : (a + 1 < n ? a + 1 : a);
    return row_lerp(s->elements, a, b, dclamp(key - a, 0, 1), attrs);
}

namespace {

bool sample_spline(const SplineData* s, const Xform& query, const Box& local, Point* out, AttrRow* attrs)
{
    const double key = spline_nearest_key(s, query.pos);
    if (s->closed && spline_interior(s, query.pos)) {
        *out = query_point(query, local, 1.0f);
        return spline_attributes(s, key, attrs);
    }
    const Xform nearest = spline_transform(s, key);
    const double distance = length(xpoint_inverse(nearest, query.pos));
    if (distance > 1.0) return false;
    *out = query_point(query, local, float(1.0 - distance));
    if (!(out->density > 0)) return false;
    return spline_attributes(s, key, attrs);
}

bool project_spline(const SplineData* s, const Xform& query, const ProjectionFlags& flags, Point* out, AttrRow* attrs)
{
    if (s->control.empty()) return false;
    const double key = spline_nearest_key(s, query.pos);
    const Xform at_key = spline_transform(s, key);
    *out = default_point();
    out->transform.pos = flags.positions ? at_key.pos : query.pos;
    out->transform.rot = flags.rotations ? at_key.rot : query.rot;
    out->transform.scale = flags.scales ? at_key.scale : query.scale;
    out->seed = seed_from_position(at_key.pos, s->seed_quantum);
    return spline_attributes(s, key, attrs);
}

/* ---- volumes ------------------------------------------------------------------ */
bool half_open(double v, double lo, double hi) { return v >= lo && v < hi; }

bool sample_volume(const VolumeData* v, const Xform& query, const Box& local, Point* out)
{
    const Vec3 p = query.pos;
    if (!half_open(p.x, v->clip.min.x, v->clip.max.x) || !half_open(p.y, v->clip.min.y, v->clip.max.y) ||
        !half_open(p.z, v->clip.min.z, v->clip.max.z))
        return false;
    float density = 0;
    if (v->steepness >= 1.0f) {
        const Vec3 l = xpoint_inverse(v->transform, p);
        const Vec3 h = v->half_extents;
        density = half_open(l.x, -h.x, h.x) && half_open(l.y, -h.y, h.y) && half_open(l.z, -h.z, h.z) ? 1.0f : 0.0f;
    } else {
        Point box_point = default_point();
        box_point.transform = v->transform;
        box_point.bounds_min = -v->half_extents;
        box_point.bounds_max = v->half_extents;
        box_point.steepness = v->steepness;
        density = float(manhattan_density(box_point, p));
    }
    if (!(density > 0)) return false;
    *out = query_point(query, local, density);
    return true;
}

/* ---- meshes ------------------------------------------------------------------- */
// The triangle hit of the vertical line through `world` nearest to its height.
bool mesh_hit(const MeshData* m, Vec3 world, Vec3* position, Vec3* normal)
{
    double best = DBL_MAX;
    for (uint32_t t = 0; t + 2 < m->indices.size(); t += 3) {
        const Vec3 a = xpoint(m->transform, m->positions[m->indices[t]]);
        const Vec3 b = xpoint(m->transform, m->positions[m->indices[t + 1]]);
        const Vec3 c = xpoint(m->transform, m->positions[m->indices[t + 2]]);
        const double det = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
        if (dabs(det) < kSmall) continue;
        const double u = ((b.y - c.y) * (world.x - c.x) + (c.x - b.x) * (world.y - c.y)) / det;
        const double v = ((c.y - a.y) * (world.x - c.x) + (a.x - c.x) * (world.y - c.y)) / det;
        const double w = 1.0 - u - v;
        if (u < -1e-9 || v < -1e-9 || w < -1e-9) continue;
        const double z = u * a.z + v * b.z + w * c.z;
        const double d = dabs(z - world.z);
        if (d >= best) continue;
        best = d;
        *position = v3(world.x, world.y, z);
        Vec3 n = normalize(cross(b - a, c - a), v3(0, 0, 1));
        if (n.z < 0) n = -n;
        *normal = n;
    }
    return best < DBL_MAX;
}

bool project_mesh(const MeshData* m, const Xform& query, const ProjectionFlags& flags, Point* out)
{
    Vec3 position, normal;
    if (!mesh_hit(m, query.pos, &position, &normal)) return false;
    *out = default_point();
    out->transform.pos = flags.positions ? position : query.pos;
    out->transform.rot = flags.rotations ? surface_rotation(normal) : query.rot;
    out->transform.scale = query.scale;
    out->seed = seed_from_position(position, m->seed_quantum);
    return true;
}

/* ---- composites ---------------------------------------------------------------- */
float union_density(float a, float b, uint32_t function)
{
    switch (function) {
    case AGES_PCG_UNIONDENS_CLAMPED_ADDITION: return fclamp(a + b, 0.0f, 1.0f);
    case AGES_PCG_UNIONDENS_BINARY: return (a > 0 || b > 0) ? 1.0f : 0.0f;
    default: return a > b ? a : b;
    }
}

// True when sampling the data moves the query (surfaces and what contains them).
bool moves_query(const Data* d)
{
    if (data_kind(d) & AGES_PCG_DATA_SURFACE) return true;
    if (data_kind(d) != AGES_PCG_DATA_COMPOSITE) return false;
    const CompositeData* c = static_cast<const CompositeData*>(d);
    if (c->type == COMPOSITE_PROJECTION) return c->children.size() > 1 && moves_query(c->children[1]);
    if (c->type == COMPOSITE_DIFFERENCE) return !c->children.empty() && moves_query(c->children[0]);
    for (uint32_t i = 0; i < c->children.size(); ++i)
        if (moves_query(c->children[i])) return true;
    return false;
}

// The first child that moves the query is sampled first and the others where it
// lands; otherwise all are sampled at the query, in the order they were added.
bool sample_union(Data* const* children, uint32_t count, uint32_t function, const Xform& query, const Box& local,
                  Point* out, AttrRow* attrs, ages::Host host, const Frame& frame)
{
    bool found = false;
    Xform at = query;
    uint32_t first = count;
    for (uint32_t i = 0; i < count && first == count; ++i)
        if (moves_query(children[i])) first = i;
    if (first < count && spatial_sample(children[first], query, local, out, attrs)) {
        at = out->transform;
        found = true;
        if (function == AGES_PCG_UNIONDENS_BINARY && out->density > 0) out->density = 1.0f;
    }
    AttrRow other;
    other.init(host);
    for (uint32_t i = 0; i < count; ++i) {
        if (i == first) continue;
        Point p;
        other.clear();
        if (!spatial_sample(children[i], at, local, &p, attrs ? (found ? &other : attrs) : nullptr)) continue;
        if (!found) {
            *out = p;
            found = true;
        } else {
            out->density = union_density(out->density, p.density, function);
            out->color = Vec4{dmax(out->color.x, p.color.x), dmax(out->color.y, p.color.y),
                              dmax(out->color.z, p.color.z), dmax(out->color.w, p.color.w)};
            if (attrs && !attr_row_merge(*attrs, other, AGES_PCG_MDOP_MAX, frame)) return false;
        }
    }
    return found && out->density > 0;
}

// Moves `p` onto what the target returned and merges the target's attributes.
bool apply_projection(const CompositeData* c, const ProjectionFlags& flags, const Point& target, Point* p, AttrRow* attrs,
                      AttrRow* other)
{
    if (flags.positions) p->transform.pos = target.transform.pos;
    if (flags.rotations) p->transform.rot = target.transform.rot;
    if (flags.scales) p->transform.scale = target.transform.scale;
    const Vec4 a = p->color, b = target.color;
    switch (c->projection.color_blend) {
    case AGES_PCG_COLORBLEND_TARGET: p->color = b; break;
    case AGES_PCG_COLORBLEND_ADD: p->color = Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; break;
    case AGES_PCG_COLORBLEND_SUBTRACT: p->color = Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; break;
    case AGES_PCG_COLORBLEND_MULTIPLY: p->color = Vec4{a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w}; break;
    default: break;
    }
    p->density *= target.density;
    if (!attrs) return true;
    // Exclude (or include only) the listed target attributes.
    for (uint32_t i = 0; i < other->items.size();) {
        bool listed = false;
        for (uint32_t k = 0; k < c->projection_attributes.size(); ++k)
            listed = listed || c->projection_attributes[k] == other->items[i].name_id;
        const bool keep = c->projection.attribute_mode == AGES_PCG_ATTRLIST_INCLUDE ? listed : !listed;
        if (keep) ++i;
        else other->items.remove_at(i);
    }
    return attr_row_merge(*attrs, *other, c->projection.attribute_merge, c->frame);
}

bool sample_composite(const CompositeData* c, const Xform& query, const Box& local, Point* out, AttrRow* attrs)
{
    const uint32_t n = c->children.size();
    if (n == 0) return false;
    switch (c->type) {
    case COMPOSITE_UNION:
        return sample_union(c->children.data(), n, c->density_function, query, local, out, attrs,
                            c->host, c->frame);
    case COMPOSITE_INTERSECTION: {
        // The first child that moves the query is sampled first, so the others
        // are asked where it lands.
        uint32_t first = 0;
        while (first < n && !moves_query(c->children[first])) ++first;
        if (first == n) first = 0;
        if (!spatial_sample(c->children[first], query, local, out, attrs)) return false;
        AttrRow other;
        other.init(c->host);
        for (uint32_t i = 0; i < n; ++i) {
            if (i == first) continue;
            Point p;
            other.clear();
            if (!spatial_sample(c->children[i], out->transform, local, &p, attrs ? &other : nullptr)) return false;
            const float a = out->density;
            const Vec4 color = out->color;
            *out = p;
            out->density = c->density_function == AGES_PCG_INTERDENS_MINIMUM ? (a < p.density ? a : p.density) : a * p.density;
            out->color = Vec4{color.x * p.color.x, color.y * p.color.y, color.z * p.color.z, color.w * p.color.w};
            if (attrs && !attr_row_merge(*attrs, other, AGES_PCG_MDOP_MIN, c->frame)) return false;
        }
        return true;
    }
    case COMPOSITE_DIFFERENCE: {
        if (!spatial_sample(c->children[0], query, local, out, attrs)) return false;
        if (n == 1) return true;
        const uint32_t function = c->density_function == AGES_PCG_DIFFDENS_CLAMPED_SUBTRACTION
                                      ? AGES_PCG_UNIONDENS_CLAMPED_ADDITION
                                      : c->density_function == AGES_PCG_DIFFDENS_BINARY ? AGES_PCG_UNIONDENS_BINARY
                                                                                        : AGES_PCG_UNIONDENS_MAXIMUM;
        Point diff;
        AttrRow other;
        other.init(c->host);
        const bool diff_attributes = attrs && c->union_type != 0;  // difference reuses union_type as its flag
        if (!sample_union(c->children.data() + 1, n - 1, function, query, local, &diff,
                          diff_attributes ? &other : nullptr, c->host, c->frame))
            return true;
        out->density = c->density_function == AGES_PCG_DIFFDENS_BINARY
                           ? 0.0f
                           : (out->density > diff.density ? out->density - diff.density : 0.0f);
        if (diff_attributes && out->density > 0 && !attr_row_merge(*attrs, other, AGES_PCG_MDOP_SUB, c->frame))
            return false;
        return out->density > 0;
    }
    case COMPOSITE_PROJECTION: {
        if (n < 2 || !spatial_sample(c->children[0], query, local, out, attrs)) return false;
        AttrRow other;
        other.init(c->host);
        Point target;
        ProjectionFlags flags;
        flags.positions = c->projection.project_positions != 0;
        flags.rotations = c->projection.project_rotations != 0;
        flags.scales = c->projection.project_scales != 0;
        if (!spatial_project(c->children[1], out->transform, box(out->bounds_min, out->bounds_max), flags, &target,
                             attrs ? &other : nullptr))
            return false;
        return apply_projection(c, flags, target, out, attrs, &other);
    }
    default: return false;
    }
}

}  // namespace

/* ---- shared ---------------------------------------------------------------------- */
Quat surface_rotation(Vec3 n)
{
    n = normalize(n, v3(0, 0, 1));
    const double k = n.y * n.y + n.z * n.z;
    if (k < 1e-12) return qbetween(v3(0, 0, 1), n);
    const Vec3 forward = normalize(v3(0, n.z, -n.y));
    const Vec3 right = normalize(v3(k, -n.x * n.y, -n.x * n.z));
    return qfrom_axes(right, forward, n);
}

bool heightfield_at(const HeightfieldData* h, double lx, double ly, double* height, Vec3* normal, AttrRow* layers)
{
    const double fx = lx / h->sx, fy = ly / h->sy;
    const double edge = 1e-9;
    if (!(fx >= -edge && fy >= -edge && fx <= double(h->nx - 1) + edge && fy <= double(h->ny - 1) + edge)) return false;
    const double cx = dclamp(fx, 0, double(h->nx - 1)), cy = dclamp(fy, 0, double(h->ny - 1));
    const uint32_t x0 = uint32_t(cx), y0 = uint32_t(cy);
    const uint32_t x1 = x0 + 1 < h->nx ? x0 + 1 : x0, y1 = y0 + 1 < h->ny ? y0 + 1 : y0;
    const double tx = cx - x0, ty = cy - y0;
    const uint32_t i00 = y0 * h->nx + x0, i10 = y0 * h->nx + x1, i01 = y1 * h->nx + x0, i11 = y1 * h->nx + x1;
    *height = dlerp(dlerp(h->heights[i00], h->heights[i10], tx), dlerp(h->heights[i01], h->heights[i11], tx), ty);
    if (normal) {
        const Vec3 a = normalize(vlerp(h->normals[i00], h->normals[i10], tx), v3(0, 0, 1));
        const Vec3 b = normalize(vlerp(h->normals[i01], h->normals[i11], tx), v3(0, 0, 1));
        *normal = normalize(vlerp(a, b, ty), v3(0, 0, 1));
    }
    if (layers) {
        const uint32_t samples = h->nx * h->ny;
        for (uint32_t l = 0; l < h->layer_names.size(); ++l) {
            const float* w = h->layer_weights.data() + size_t(l) * samples;
            const double v = dlerp(dlerp(w[i00], w[i10], tx), dlerp(w[i01], w[i11], tx), ty);
            if (!layers->set(h->layer_names[l], value_f32(float(v)))) return false;
        }
    }
    return true;
}

/* ---- spline evaluation ------------------------------------------------------------ */
uint32_t spline_segments(const SplineData* s)
{
    const uint32_t n = s->control.size();
    if (n < 2) return 0;
    return s->closed ? n : n - 1;
}

namespace {
struct Segment {
    const SplinePoint* a;
    const SplinePoint* b;
    double t;
};
Segment segment_at(const SplineData* s, double key)
{
    const uint32_t segments = spline_segments(s), n = s->control.size();
    if (!segments) return Segment{&s->control[0], &s->control[0], 0};
    const double k = dclamp(key, 0, double(segments));
    uint32_t i = uint32_t(k);
    if (i >= segments) i = segments - 1;
    return Segment{&s->control[i], &s->control[(i + 1) % n], k - i};
}
}  // namespace

Vec3 spline_position(const SplineData* s, double key)
{
    const Segment g = segment_at(s, key);
    const double t = g.t;
    if (g.a->interp == AGES_PCG_INTERP_CONSTANT) return g.a->position;
    if (g.a->interp == AGES_PCG_INTERP_LINEAR) return vlerp(g.a->position, g.b->position, t);
    const double t2 = t * t, t3 = t2 * t;
    return g.a->position * (2 * t3 - 3 * t2 + 1) + g.a->leave * (t3 - 2 * t2 + t) + g.b->position * (-2 * t3 + 3 * t2) +
           g.b->arrive * (t3 - t2);
}

Vec3 spline_derivative(const SplineData* s, double key)
{
    const Segment g = segment_at(s, key);
    const double t = g.t;
    if (g.a->interp != AGES_PCG_INTERP_CURVE) return g.b->position - g.a->position;
    const double t2 = t * t;
    return g.a->position * (6 * t2 - 6 * t) + g.a->leave * (3 * t2 - 4 * t + 1) + g.b->position * (-6 * t2 + 6 * t) +
           g.b->arrive * (3 * t2 - 2 * t);
}

Xform spline_transform(const SplineData* s, double key)
{
    const Segment g = segment_at(s, key);
    const Vec3 local = spline_position(s, key);
    const Quat control = qnlerp(g.a->rotation, g.b->rotation, g.t);
    Vec3 tangent = spline_derivative(s, key);
    Vec3 forward = normalize(qrotate(s->transform.rot, tangent * s->transform.scale), v3(0, 1, 0));
    const Vec3 up_hint = normalize(qrotate(s->transform.rot, qrotate(control, v3(0, 0, 1))), v3(0, 0, 1));
    Vec3 right = cross(forward, up_hint);
    if (length_sq(right) < 1e-10) right = cross(forward, v3(1, 0, 0));
    right = normalize(right, v3(1, 0, 0));
    const Vec3 up = cross(right, forward);
    Xform out;
    out.rot = qfrom_axes(right, forward, up);
    out.pos = xpoint(s->transform, local);
    out.scale = vlerp(g.a->scale, g.b->scale, g.t) * vabs(s->transform.scale);
    return out;
}

namespace {
// Arc length of keys [a, b] within one segment (five-point Gauss-Legendre).
double arc_length(const SplineData* s, double a, double b)
{
    static const double kNode[5] = {0.0, -0.5384693101056831, 0.5384693101056831, -0.906179845938664, 0.906179845938664};
    static const double kWeight[5] = {0.5688888888888889, 0.4786286704993665, 0.4786286704993665, 0.2369268850561891,
                                      0.2369268850561891};
    const double mid = (a + b) * 0.5, half = (b - a) * 0.5;
    // Evaluate inside the segment so the derivative never straddles two.
    double sum = 0;
    for (int i = 0; i < 5; ++i)
        sum += kWeight[i] * length(spline_derivative(s, mid + half * kNode[i]) * s->transform.scale);
    return sum * half;
}
constexpr uint32_t kReparamSteps = 10;
}  // namespace

bool spline_build_reparam(SplineData* s)
{
    const uint32_t segments = spline_segments(s);
    s->reparam_steps = kReparamSteps;
    if (!s->reparam.resize(segments * kReparamSteps + 1)) return false;
    double total = 0;
    s->reparam[0] = 0;
    for (uint32_t i = 0; i < segments * kReparamSteps; ++i) {
        total += arc_length(s, double(i) / kReparamSteps, double(i + 1) / kReparamSteps);
        s->reparam[i + 1] = float(total);
    }
    return true;
}

double spline_length(const SplineData* s) { return s->reparam.empty() ? 0.0 : s->reparam[s->reparam.size() - 1]; }

double spline_key_at_distance(const SplineData* s, double distance)
{
    const uint32_t n = s->reparam.size();
    if (n < 2) return 0;
    if (distance <= 0) return 0;
    if (distance >= s->reparam[n - 1]) return double(spline_segments(s));
    uint32_t lo = 0, hi = n - 1;
    while (hi - lo > 1) {
        const uint32_t mid = (lo + hi) / 2;
        if (s->reparam[mid] <= distance) lo = mid;
        else hi = mid;
    }
    const double span = double(s->reparam[hi]) - s->reparam[lo];
    const double f = span > 0 ? (distance - s->reparam[lo]) / span : 0;
    return (lo + f) / s->reparam_steps;
}

double spline_distance_at_key(const SplineData* s, double key)
{
    const uint32_t n = s->reparam.size();
    if (n < 2) return 0;
    const double at = dclamp(key * s->reparam_steps, 0, double(n - 1));
    const uint32_t i = uint32_t(at);
    return i + 1 < n ? dlerp(s->reparam[i], s->reparam[i + 1], at - i) : s->reparam[n - 1];
}

double spline_nearest_key(const SplineData* s, Vec3 world)
{
    const uint32_t segments = spline_segments(s);
    if (!segments) return 0;
    const auto distance_sq = [&](double k) { return length_sq(xpoint(s->transform, spline_position(s, k)) - world); };
    constexpr uint32_t kCoarse = 8;
    double best_key = 0, best = distance_sq(0);
    for (uint32_t i = 1; i <= segments * kCoarse; ++i) {
        const double k = double(i) / kCoarse, d = distance_sq(k);
        if (d < best) {
            best = d;
            best_key = k;
        }
    }
    double lo = dmax(0.0, best_key - 1.0 / kCoarse), hi = dmin(double(segments), best_key + 1.0 / kCoarse);
    for (int i = 0; i < 32; ++i) {
        const double a = lo + (hi - lo) / 3, b = hi - (hi - lo) / 3;
        if (distance_sq(a) <= distance_sq(b)) hi = b;
        else lo = a;
    }
    const double refined = (lo + hi) * 0.5;
    return distance_sq(refined) <= best ? refined : best_key;
}

bool spline_interior(const SplineData* s, Vec3 world)
{
    const uint32_t segments = spline_segments(s);
    if (!s->closed || segments < 3) return false;
    constexpr uint32_t kSteps = 16;
    const uint32_t n = segments * kSteps;
    bool inside = false;
    Vec3 prev = xpoint(s->transform, spline_position(s, 0));
    for (uint32_t i = 1; i <= n; ++i) {
        const Vec3 next = xpoint(s->transform, spline_position(s, i == n ? 0.0 : double(i) / kSteps));
        if ((prev.y > world.y) != (next.y > world.y)) {
            const double x = prev.x + (world.y - prev.y) / (next.y - prev.y) * (next.x - prev.x);
            if (world.x < x) inside = !inside;
        }
        prev = next;
    }
    return inside;
}

/* ---- data ----------------------------------------------------------------------- */
Box spatial_bounds(const Data* d)
{
    switch (data_kind(d)) {
    case AGES_PCG_DATA_POINT: {
        const PointData* p = as_points(d);
        Box out = box_empty();
        for (uint32_t i = 0; i < p->points.size(); ++i)
            out = box_union(out, density_bounds(point_to_c(p->frame, p->points.get(i))));
        return out;
    }
    case AGES_PCG_DATA_HEIGHTFIELD: {
        const HeightfieldData* h = static_cast<const HeightfieldData*>(d);
        double lo = DBL_MAX, hi = -DBL_MAX;
        for (uint32_t i = 0; i < h->heights.size(); ++i) {
            lo = dmin(lo, h->heights[i]);
            hi = dmax(hi, h->heights[i]);
        }
        return box_transform(box(v3(0, 0, lo), v3((h->nx - 1) * h->sx, (h->ny - 1) * h->sy, hi)), h->transform);
    }
    case AGES_PCG_DATA_SPLINE: {
        const SplineData* s = static_cast<const SplineData*>(d);
        Box out = box_empty();
        for (uint32_t i = 0; i < s->control.size(); ++i) {
            const SplinePoint& c = s->control[i];
            const Vec3 r = v3s(comp_max(vabs(c.scale)));
            const Vec3 handles[3] = {c.position, c.position + c.leave / 3.0, c.position - c.arrive / 3.0};
            for (const Vec3& h : handles) {
                const Vec3 w = xpoint(s->transform, h);
                box_add(out, w - r);
                box_add(out, w + r);
            }
        }
        return out;
    }
    case AGES_PCG_DATA_VOLUME: {
        const VolumeData* v = static_cast<const VolumeData*>(d);
        return box_overlap(box_transform(box(-v->half_extents, v->half_extents), v->transform), v->clip);
    }
    case AGES_PCG_DATA_MESH: {
        const MeshData* m = static_cast<const MeshData*>(d);
        Box out = box_empty();
        for (uint32_t i = 0; i < m->positions.size(); ++i) box_add(out, xpoint(m->transform, m->positions[i]));
        return out;
    }
    case AGES_PCG_DATA_HOST_SURFACE: return static_cast<const HostSurfaceData*>(d)->volume;
    case AGES_PCG_DATA_COMPOSITE: {
        const CompositeData* c = static_cast<const CompositeData*>(d);
        if (c->children.empty()) return box_empty();
        Box out = spatial_bounds(c->children[0]);
        for (uint32_t i = 1; i < c->children.size(); ++i) {
            const Box b = spatial_bounds(c->children[i]);
            if (c->type == COMPOSITE_UNION) out = box_union(out, b);
            else if (c->type == COMPOSITE_INTERSECTION) out = box_overlap(out, b);
            else if (c->type == COMPOSITE_PROJECTION && box_valid(out) && box_valid(b)) {
                // Footprint of both, heights of the target.
                out.min = v3(dmax(out.min.x, b.min.x), dmax(out.min.y, b.min.y), b.min.z);
                out.max = v3(dmin(out.max.x, b.max.x), dmin(out.max.y, b.max.y), b.max.z);
            }
        }
        return out;
    }
    default: return box_empty();
    }
}

int spatial_dimension(const Data* d)
{
    switch (data_kind(d)) {
    case AGES_PCG_DATA_POINT: return 0;
    case AGES_PCG_DATA_SPLINE: return 1;
    case AGES_PCG_DATA_HEIGHTFIELD:
    case AGES_PCG_DATA_HOST_SURFACE:
    case AGES_PCG_DATA_MESH: return 2;
    case AGES_PCG_DATA_COMPOSITE: {
        const CompositeData* c = static_cast<const CompositeData*>(d);
        int out = c->type == COMPOSITE_UNION ? 0 : 3;
        const uint32_t n = c->type == COMPOSITE_DIFFERENCE || c->type == COMPOSITE_PROJECTION ? 1 : c->children.size();
        for (uint32_t i = 0; i < n && i < c->children.size(); ++i) {
            const int dim = spatial_dimension(c->children[i]);
            if (c->type == COMPOSITE_UNION ? dim > out : dim < out) out = dim;
        }
        return out;
    }
    default: return 3;
    }
}

bool spatial_samplable(const Data* d)
{
    if (data_kind(d) == AGES_PCG_DATA_HOST_SURFACE) return false;
    if (data_kind(d) == AGES_PCG_DATA_COMPOSITE) {
        const CompositeData* c = static_cast<const CompositeData*>(d);
        for (uint32_t i = 0; i < c->children.size(); ++i)
            if (!spatial_samplable(c->children[i])) return false;
    }
    return true;
}

bool spatial_sample(const Data* d, const Xform& query, const Box& local, Point* out, AttrRow* attrs)
{
    switch (data_kind(d)) {
    case AGES_PCG_DATA_POINT: {  // a projection that moves nothing
        ProjectionFlags none;
        none.positions = none.rotations = none.scales = false;
        return sample_points(as_points(d), query, local, none, out, attrs);
    }
    case AGES_PCG_DATA_HEIGHTFIELD:
        return sample_heightfield(static_cast<const HeightfieldData*>(d), query, local, out, attrs);
    case AGES_PCG_DATA_SPLINE: return sample_spline(static_cast<const SplineData*>(d), query, local, out, attrs);
    case AGES_PCG_DATA_VOLUME: return sample_volume(static_cast<const VolumeData*>(d), query, local, out);
    case AGES_PCG_DATA_MESH: {
        const MeshData* m = static_cast<const MeshData*>(d);
        Point surface;
        if (!project_mesh(m, query, ProjectionFlags{}, &surface)) return false;
        const Box world = box_valid(local) ? box_transform(local, query) : box(query.pos, query.pos);
        const double z = surface.transform.pos.z;
        if (z < world.min.z - kKindaSmall || z > world.max.z + kKindaSmall) return false;
        *out = query_point(query, local, 1.0f);
        return true;
    }
    case AGES_PCG_DATA_COMPOSITE: return sample_composite(static_cast<const CompositeData*>(d), query, local, out, attrs);
    default: return false;
    }
}

bool spatial_project(const Data* d, const Xform& query, const Box& local, const ProjectionFlags& flags, Point* out,
                     AttrRow* attrs)
{
    switch (data_kind(d)) {
    case AGES_PCG_DATA_POINT: return sample_points(as_points(d), query, local, flags, out, attrs);
    case AGES_PCG_DATA_HEIGHTFIELD:
        return project_heightfield(static_cast<const HeightfieldData*>(d), query, flags, out, attrs);
    case AGES_PCG_DATA_SPLINE: return project_spline(static_cast<const SplineData*>(d), query, flags, out, attrs);
    case AGES_PCG_DATA_MESH: return project_mesh(static_cast<const MeshData*>(d), query, flags, out);
    case AGES_PCG_DATA_COMPOSITE: {
        const CompositeData* c = static_cast<const CompositeData*>(d);
        // A difference projects onto its source, then subtracts there.
        if (c->type == COMPOSITE_DIFFERENCE && !c->children.empty()) {
            Point on_source;
            if (!spatial_project(c->children[0], query, local, flags, &on_source, nullptr)) return false;
            return sample_composite(c, on_source.transform, local, out, attrs);
        }
        return sample_composite(c, query, local, out, attrs);
    }
    default: return spatial_sample(d, query, local, out, attrs);
    }
}

/* ---- collapse to points ------------------------------------------------------- */
namespace {

}  // namespace

bool push_point(PointData* out, const Point& canonical, const AttrRow* attrs)
{
    if (!out->points.push(point_to_h(out->frame, canonical))) return false;
    if (!out->elements.set_rows(out->points.size())) return false;
    if (attrs) return attrs->apply(out->elements, out->points.size() - 1, out->frame);
    AttrRow none;
    none.init(out->host);
    return none.apply(out->elements, out->points.size() - 1, out->frame);
}

namespace {

bool points_heightfield(const HeightfieldData* h, PointData* out)
{
    AttrRow attrs;
    attrs.init(h->host);
    const Vec3 half = v3(h->sx * 0.5, h->sy * 0.5, dmin(h->sx, h->sy) * 0.5) * vabs(h->transform.scale);
    for (uint32_t j = 0; j < h->ny; ++j) {
        for (uint32_t i = 0; i < h->nx; ++i) {
            const uint32_t at = j * h->nx + i;
            Point p = default_point();
            p.transform.pos = xpoint(h->transform, v3(i * h->sx, j * h->sy, h->heights[at]));
            p.transform.rot = surface_rotation(h->normals[at]);
            p.bounds_min = -half;
            p.bounds_max = half;
            p.seed = int32_t(1 + at);
            attrs.clear();
            for (uint32_t l = 0; l < h->layer_names.size(); ++l)
                if (!attrs.set(h->layer_names[l], value_f32(h->layer_weights[size_t(l) * h->nx * h->ny + at])))
                    return false;
            if (!push_point(out, p, &attrs)) return false;
        }
    }
    return true;
}

bool points_spline(const SplineData* s, PointData* out)
{
    const uint32_t segments = spline_segments(s);
    const uint32_t count = s->closed ? segments : segments + 1;
    AttrRow attrs;
    attrs.init(s->host);
    for (uint32_t i = 0; i < count && !s->control.empty(); ++i) {
        const Xform x = spline_transform(s, i);
        Point p = default_point();
        p.transform = x;
        p.seed = seed_from_position(x.pos, s->seed_quantum);
        attrs.clear();
        if (!spline_attributes(s, i, &attrs) || !push_point(out, p, &attrs)) return false;
    }
    return true;
}

bool points_volume(const VolumeData* v, PointData* out)
{
    const Box b = spatial_bounds(v);
    if (!box_valid(b)) return true;
    const double voxel = 100.0 * v->seed_quantum;  // one metre
    const int64_t x0 = to_i64(dceil(b.min.x / voxel - 0.5)), x1 = to_i64(dceil(b.max.x / voxel - 0.5));
    const int64_t y0 = to_i64(dceil(b.min.y / voxel - 0.5)), y1 = to_i64(dceil(b.max.y / voxel - 0.5));
    const int64_t z0 = to_i64(dceil(b.min.z / voxel - 0.5)), z1 = to_i64(dceil(b.max.z / voxel - 0.5));
    if (double(x1 - x0) * double(y1 - y0) * double(z1 - z0) > double(1 << 22)) return false;
    for (int64_t z = z0; z < z1; ++z) {
        for (int64_t y = y0; y < y1; ++y) {
            for (int64_t x = x0; x < x1; ++x) {
                Xform at = xform_identity();
                at.pos = v3((x + 0.5) * voxel, (y + 0.5) * voxel, (z + 0.5) * voxel);
                Point p;
                if (!sample_volume(v, at, box(v3s(-voxel * 0.5), v3s(voxel * 0.5)), &p)) continue;
                p.seed = seed_from_position(at.pos, v->seed_quantum);
                if (!push_point(out, p, nullptr)) return false;
            }
        }
    }
    return true;
}

bool points_mesh(const MeshData* m, PointData* out)
{
    AttrRow attrs;
    attrs.init(m->host);
    for (uint32_t i = 0; i < m->positions.size(); ++i) {
        Point p = default_point();
        p.transform.pos = xpoint(m->transform, m->positions[i]);
        if (!m->normals.empty()) p.transform.rot = surface_rotation(qrotate(m->transform.rot, m->normals[i]));
        if (!m->colors.empty()) p.color = m->colors[i];
        p.seed = seed_from_position(p.transform.pos, m->seed_quantum);
        attrs.clear();
        if (!row_from_table(m->elements, i, &attrs) || !push_point(out, p, &attrs)) return false;
    }
    return true;
}

// Source points of a composite, each re-sampled through the whole composite.
bool points_composite(const CompositeData* c, PointData* out)
{
    const uint32_t n = c->children.size();
    if (n == 0) return true;
    uint32_t first = 0;
    if (c->type == COMPOSITE_INTERSECTION) {  // take points from the lowest dimension
        for (uint32_t i = 1; i < n; ++i)
            if (spatial_dimension(c->children[i]) < spatial_dimension(c->children[first])) first = i;
    }
    AttrRow attrs, other;
    attrs.init(c->host);
    other.init(c->host);
    const uint32_t passes = c->type == COMPOSITE_UNION ? n : 1;
    for (uint32_t pass = 0; pass < passes; ++pass) {
        const uint32_t child =
            c->type == COMPOSITE_UNION ? (c->union_type == AGES_PCG_UNION_RIGHT_TO_LEFT ? n - 1 - pass : pass) : first;
        PointData* source = spatial_to_points(c->children[child]);
        if (!source) return false;
        bool ok = true;
        for (uint32_t i = 0; ok && i < source->points.size(); ++i) {
            const Point sp = point_to_c(source->frame, source->points.get(i));
            const Box local = box(sp.bounds_min, sp.bounds_max);
            attrs.clear();
            if (!row_from_table(source->elements, i, &attrs)) {
                ok = false;
                break;
            }
            Point p = sp;
            if (c->type == COMPOSITE_DIFFERENCE) {
                if (n > 1) {
                    const uint32_t function =
                        c->density_function == AGES_PCG_DIFFDENS_CLAMPED_SUBTRACTION
                            ? AGES_PCG_UNIONDENS_CLAMPED_ADDITION
                            : c->density_function == AGES_PCG_DIFFDENS_BINARY ? AGES_PCG_UNIONDENS_BINARY
                                                                              : AGES_PCG_UNIONDENS_MAXIMUM;
                    Point diff;
                    other.clear();
                    if (sample_union(c->children.data() + 1, n - 1, function,
                                     sp.transform, local, &diff, c->union_type ? &other : nullptr, c->host, c->frame)) {
                        p.density = c->density_function == AGES_PCG_DIFFDENS_BINARY
                                        ? 0.0f
                                        : (sp.density > diff.density ? sp.density - diff.density : 0.0f);
                        if (p.density > 0) ok = attr_row_merge(attrs, other, AGES_PCG_MDOP_SUB, c->frame);
                    }
                }
            } else if (c->type == COMPOSITE_INTERSECTION) {
                bool all = true;
                for (uint32_t k = 0; ok && all && k < n; ++k) {
                    if (k == first) continue;
                    Point q;
                    other.clear();
                    if (!spatial_sample(c->children[k], p.transform, local, &q, &other) || q.density <= 0) {
                        if (c->keep_zero_density) p.density = 0;
                        else all = false;
                        continue;
                    }
                    p.density = c->density_function == AGES_PCG_INTERDENS_MINIMUM
                                    ? (p.density < q.density ? p.density : q.density)
                                    : p.density * q.density;
                    p.color = Vec4{p.color.x * q.color.x, p.color.y * q.color.y, p.color.z * q.color.z,
                                   p.color.w * q.color.w};
                    ok = attr_row_merge(attrs, other, AGES_PCG_MDOP_MIN, c->frame);
                }
                if (!all) continue;
            } else if (c->type == COMPOSITE_UNION) {
                if (c->union_type != AGES_PCG_UNION_KEEP_ALL) {
                    bool covered = false;
                    Xform here = xform_identity();  // the density at the position, without bounds
                    here.pos = sp.transform.pos;
                    for (uint32_t earlier = 0; !covered && earlier < pass; ++earlier) {
                        const uint32_t k = c->union_type == AGES_PCG_UNION_RIGHT_TO_LEFT ? n - 1 - earlier : earlier;
                        Point q;
                        covered = spatial_sample(c->children[k], here, box(v3s(0), v3s(0)), &q, nullptr) &&
                                  q.density != 0;
                    }
                    if (covered) continue;
                    for (uint32_t later = pass + 1; ok && later < n; ++later) {
                        const uint32_t k = c->union_type == AGES_PCG_UNION_RIGHT_TO_LEFT ? n - 1 - later : later;
                        Point q;
                        other.clear();
                        if (!spatial_sample(c->children[k], sp.transform, local, &q, &other)) continue;
                        p.density = union_density(p.density, q.density, c->density_function);
                        ok = attr_row_merge(attrs, other, AGES_PCG_MDOP_MAX, c->frame);
                    }
                }
                if (c->density_function == AGES_PCG_UNIONDENS_BINARY && p.density > 0) p.density = 1.0f;
            } else {  // projection
                Point target;
                other.clear();
                ProjectionFlags flags;
                flags.positions = c->projection.project_positions != 0;
                flags.rotations = c->projection.project_rotations != 0;
                flags.scales = c->projection.project_scales != 0;
                if (!spatial_project(c->children[1], sp.transform, local, flags, &target, &other)) {
                    if (!c->projection.keep_zero_density_points) continue;
                    p.density = 0;
                } else {
                    ok = apply_projection(c, flags, target, &p, &attrs, &other);
                }
            }
            const bool keep_zero = (c->type == COMPOSITE_PROJECTION && c->projection.keep_zero_density_points) ||
                                   (c->type == COMPOSITE_DIFFERENCE && c->keep_zero_density);
            // A union keeps what its parts hold, an intersection decided above.
            if (p.density <= 0 && !keep_zero && c->type != COMPOSITE_UNION && c->type != COMPOSITE_INTERSECTION)
                continue;
            ok = ok && push_point(out, p, &attrs);
        }
        data_free(source);
        if (!ok) return false;
    }
    return true;
}

}  // namespace

PointData* spatial_to_points(const Data* d)
{
    if (data_kind(d) == AGES_PCG_DATA_POINT) return point_data_clone(as_points(d));
    const PcgData* src = as_pcg(d);
    ages::Host host = src->host;
    PointData* out = point_data_new(host, src->frame);
    if (!out) return nullptr;
    bool ok = data_inherit(out, src);
    if (ok) {
        switch (data_kind(d)) {
        case AGES_PCG_DATA_HEIGHTFIELD: ok = points_heightfield(static_cast<const HeightfieldData*>(d), out); break;
        case AGES_PCG_DATA_SPLINE: ok = points_spline(static_cast<const SplineData*>(d), out); break;
        case AGES_PCG_DATA_VOLUME: ok = points_volume(static_cast<const VolumeData*>(d), out); break;
        case AGES_PCG_DATA_MESH: ok = points_mesh(static_cast<const MeshData*>(d), out); break;
        case AGES_PCG_DATA_COMPOSITE: ok = points_composite(static_cast<const CompositeData*>(d), out); break;
        default: break;  // no points without host queries
        }
    }
    if (!ok) {
        data_free(out);
        return nullptr;
    }
    out->points.compact();
    return out;
}

}  // namespace pcg
}  // namespace ages
