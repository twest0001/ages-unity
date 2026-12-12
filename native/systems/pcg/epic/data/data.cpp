// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/PCGData.cpp, Private/Data/PCGSpatialData.cpp,
//   PCGBasePointData.cpp, PCGParamData.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "epic/data/data.hpp"

#include "ages/core/blob.hpp"
#include "epic/data/point_index.hpp"
#include "epic/data/spatial.hpp"

namespace ages {
namespace pcg {

namespace {

template <class T>
void destroy_as(Data* d, ages::Host& host)
{
    host.destroy(static_cast<T*>(d));
}
void destroy_points(Data* d, ages::Host& host)
{
    PointData* p = static_cast<PointData*>(d);
    point_index_free(host, p->index);
    host.destroy(p);
}
void destroy_composite(Data* d, ages::Host& host)
{
    CompositeData* c = static_cast<CompositeData*>(d);
    for (uint32_t i = 0; i < c->children.size(); ++i) data_release(c->children[i], host);
    host.destroy(c);
}

uint64_t table_bytes(const PcgData* d) { return d->elements.bytes() + d->domain.bytes(); }

uint64_t bytes_points(const Data* d)
{
    return sizeof(PointData) + as_points(d)->points.bytes() + table_bytes(as_pcg(d));
}
uint64_t bytes_params(const Data* d) { return sizeof(ParamData) + table_bytes(as_pcg(d)); }
uint64_t bytes_heightfield(const Data* d)
{
    const HeightfieldData* h = static_cast<const HeightfieldData*>(d);
    return sizeof(*h) + uint64_t(h->heights.capacity()) * 8 + uint64_t(h->normals.capacity()) * sizeof(Vec3) +
           uint64_t(h->layer_weights.capacity()) * 4 + table_bytes(h);
}
uint64_t bytes_spline(const Data* d)
{
    const SplineData* s = static_cast<const SplineData*>(d);
    return sizeof(*s) + uint64_t(s->control.capacity()) * sizeof(SplinePoint) + uint64_t(s->reparam.capacity()) * 4 +
           table_bytes(s);
}
uint64_t bytes_volume(const Data* d) { return sizeof(VolumeData) + table_bytes(as_pcg(d)); }
uint64_t bytes_mesh(const Data* d)
{
    const MeshData* m = static_cast<const MeshData*>(d);
    return sizeof(*m) + uint64_t(m->positions.capacity() + m->normals.capacity()) * sizeof(Vec3) +
           uint64_t(m->colors.capacity()) * sizeof(Vec4) + uint64_t(m->uvs.capacity()) * sizeof(Vec2) +
           uint64_t(m->indices.capacity()) * 4 + table_bytes(m);
}
uint64_t bytes_surface(const Data* d) { return sizeof(HostSurfaceData) + table_bytes(as_pcg(d)); }
uint64_t bytes_composite(const Data* d)
{
    const CompositeData* c = static_cast<const CompositeData*>(d);
    return sizeof(*c) + uint64_t(c->children.capacity()) * sizeof(Data*) + table_bytes(c);
}

uint64_t count_points(const Data* d) { return as_points(d)->points.size(); }
uint64_t count_params(const Data* d) { return as_pcg(d)->elements.rows(); }
uint64_t count_heightfield(const Data* d)
{
    const HeightfieldData* h = static_cast<const HeightfieldData*>(d);
    return uint64_t(h->nx) * h->ny;
}
uint64_t count_spline(const Data* d) { return static_cast<const SplineData*>(d)->control.size(); }
uint64_t count_one(const Data*) { return 1; }
uint64_t count_mesh(const Data* d) { return static_cast<const MeshData*>(d)->positions.size(); }

uint32_t crc_value(uint32_t crc, const void* p, size_t n) { return ages::crc32(p, n, crc); }
template <class T>
uint32_t crc_array(uint32_t crc, const ages::Array<T>& a)
{
    const uint32_t n = a.size();
    crc = crc_value(crc, &n, sizeof n);
    return n ? crc_value(crc, a.data(), size_t(n) * sizeof(T)) : crc;
}
uint32_t crc_common(const PcgData* d)
{
    uint32_t crc = crc_value(0, &d->vt->kind, sizeof d->vt->kind);
    crc = crc_value(crc, d->tags.ids, size_t(d->tags.count) * 4);
    crc = d->elements.crc(crc);
    return d->domain.crc(crc);
}
template <class T>
uint32_t crc_column(uint32_t crc, const Column<T>& c, uint32_t n)
{
    if (c.is_single()) {
        for (uint32_t i = 0; i < n; ++i) crc = crc_value(crc, &c.single(), sizeof(T));
        return crc;
    }
    return crc_value(crc, c.array(), size_t(n) * sizeof(T));
}

uint32_t crc_points(const Data* d)
{
    const PointData* p = as_points(d);
    const uint32_t n = p->points.size();
    uint32_t crc = crc_value(crc_common(p), &n, sizeof n);
    crc = crc_column(crc, p->points.transform, n);
    crc = crc_column(crc, p->points.density, n);
    crc = crc_column(crc, p->points.bounds_min, n);
    crc = crc_column(crc, p->points.bounds_max, n);
    crc = crc_column(crc, p->points.color, n);
    crc = crc_column(crc, p->points.steepness, n);
    return crc_column(crc, p->points.seed, n);
}
uint32_t crc_params(const Data* d) { return crc_common(as_pcg(d)); }
uint32_t crc_heightfield(const Data* d)
{
    const HeightfieldData* h = static_cast<const HeightfieldData*>(d);
    uint32_t crc = crc_value(crc_common(h), &h->transform, sizeof h->transform);
    crc = crc_value(crc, &h->nx, sizeof h->nx);
    crc = crc_value(crc, &h->sx, sizeof h->sx);
    crc = crc_value(crc, &h->sy, sizeof h->sy);
    crc = crc_array(crc, h->heights);
    crc = crc_array(crc, h->normals);
    crc = crc_array(crc, h->layer_names);
    return crc_array(crc, h->layer_weights);
}
uint32_t crc_spline(const Data* d)
{
    const SplineData* s = static_cast<const SplineData*>(d);
    uint32_t crc = crc_value(crc_common(s), &s->transform, sizeof s->transform);
    const uint32_t closed = s->closed;
    crc = crc_value(crc, &closed, sizeof closed);
    return crc_array(crc, s->control);
}
uint32_t crc_volume(const Data* d)
{
    const VolumeData* v = static_cast<const VolumeData*>(d);
    uint32_t crc = crc_value(crc_common(v), &v->transform, sizeof v->transform);
    crc = crc_value(crc, &v->half_extents, sizeof v->half_extents);
    crc = crc_value(crc, &v->clip, sizeof v->clip);
    return crc_value(crc, &v->steepness, sizeof v->steepness);
}
uint32_t crc_mesh(const Data* d)
{
    const MeshData* m = static_cast<const MeshData*>(d);
    uint32_t crc = crc_value(crc_common(m), &m->transform, sizeof m->transform);
    crc = crc_array(crc, m->positions);
    crc = crc_array(crc, m->normals);
    crc = crc_array(crc, m->colors);
    crc = crc_array(crc, m->uvs);
    return crc_array(crc, m->indices);
}
uint32_t crc_surface(const Data* d)
{
    const HostSurfaceData* s = static_cast<const HostSurfaceData*>(d);
    uint32_t crc = crc_value(crc_common(s), &s->volume, sizeof s->volume);
    crc = crc_value(crc, &s->ray_direction, sizeof s->ray_direction);
    crc = crc_value(crc, &s->ray_length, sizeof s->ray_length);
    crc = crc_value(crc, &s->layer_mask, sizeof s->layer_mask);
    crc = crc_value(crc, &s->query_flags, sizeof s->query_flags);
    crc = crc_value(crc, &s->hit_object_name, sizeof s->hit_object_name);
    return crc_value(crc, &s->serial, sizeof s->serial);
}
uint32_t crc_composite(const Data* d)
{
    const CompositeData* c = static_cast<const CompositeData*>(d);
    uint32_t crc = crc_value(crc_common(c), &c->type, sizeof c->type);
    crc = crc_value(crc, &c->union_type, sizeof c->union_type);
    crc = crc_value(crc, &c->keep_zero_density, sizeof c->keep_zero_density);
    crc = crc_value(crc, &c->density_function, sizeof c->density_function);
    crc = crc_value(crc, &c->projection, sizeof c->projection);
    crc = crc_array(crc, c->projection_attributes);
    for (uint32_t i = 0; i < c->children.size(); ++i) {
        const uint32_t child = c->children[i]->vt->content_crc(c->children[i]);
        crc = crc_value(crc, &child, sizeof child);
    }
    return crc;
}

Box host_bounds(const Data* d) { return as_pcg(d)->frame.to_h(spatial_bounds(d)); }

/* ---- inspection ------------------------------------------------------------- */
ages_result info_attributes(const Data* d, ages_pcg_attr_info* out, uint32_t cap, uint32_t* n)
{
    if (!n || (cap && !out)) return AGES_ERR_INVALID_ARG;
    const PcgData* p = as_pcg(d);
    const uint32_t total = p->elements.column_count() + p->domain.column_count();
    *n = total;
    if (cap < total) return AGES_ERR_BUFFER_TOO_SMALL;
    uint32_t at = 0;
    for (uint32_t pass = 0; pass < 2; ++pass) {
        const AttrTable& t = pass ? p->domain : p->elements;
        for (uint32_t i = 0; i < t.column_count(); ++i, ++at) {
            out[at] = ages_pcg_attr_info{};
            out[at].name_id = t.column(i).name_id;
            out[at].type = t.column(i).type;
            out[at].domain = pass ? AGES_PCG_DOMAIN_DATA : AGES_PCG_DOMAIN_ELEMENTS;
        }
    }
    return AGES_OK;
}

ages_result read_points(const Data* d, uint64_t first, ages_pcg_point* out, uint32_t cap, uint32_t* n)
{
    if (!n || (cap && !out)) return AGES_ERR_INVALID_ARG;
    const PointArray& pts = as_points(d)->points;
    uint32_t count = 0;
    for (uint64_t i = first; i < pts.size() && count < cap; ++i, ++count) {
        const Point p = pts.get(uint32_t(i));
        ages_pcg_point& o = out[count];
        o = ages_pcg_point{};
        o.transform = p.transform;
        o.bounds_min = p.bounds_min;
        o.bounds_max = p.bounds_max;
        o.color[0] = p.color.x;
        o.color[1] = p.color.y;
        o.color[2] = p.color.z;
        o.color[3] = p.color.w;
        o.density = p.density;
        o.steepness = p.steepness;
        o.seed = p.seed;
    }
    *n = count;
    return AGES_OK;
}

ages_result read_values(const Data* d, uint32_t name_id, int32_t domain, uint64_t first, ages_view out, uint32_t* n)
{
    if (!n || (out.count && !out.data)) return AGES_ERR_INVALID_ARG;
    const PcgData* p = as_pcg(d);
    const AttrTable& t = domain == AGES_PCG_DOMAIN_DATA ? p->domain : p->elements;
    const int32_t col = t.find(name_id);
    if (col < 0) return AGES_ERR_NOT_FOUND;
    const uint32_t size = attr_type_size(t.column(uint32_t(col)).type);
    if (out.count && out.stride < size) return AGES_ERR_INVALID_ARG;
    const uint64_t rows = domain == AGES_PCG_DOMAIN_DATA ? 1 : t.rows();
    uint32_t count = 0;
    for (uint64_t i = first; i < rows && count < out.count; ++i, ++count)
        value_store(t.get(col, uint32_t(i)), static_cast<uint8_t*>(out.data) + size_t(count) * out.stride);
    *n = count;
    return AGES_OK;
}

const DataVTable kPointVT = {AGES_PCG_DATA_POINT, destroy_points, bytes_points, count_points, crc_points,
                             host_bounds, info_attributes, read_points, read_values};
const DataVTable kParamVT = {AGES_PCG_DATA_PARAM, destroy_as<ParamData>, bytes_params, count_params, crc_params,
                             host_bounds, info_attributes, nullptr, read_values};
const DataVTable kHeightfieldVT = {AGES_PCG_DATA_HEIGHTFIELD, destroy_as<HeightfieldData>, bytes_heightfield,
                                   count_heightfield, crc_heightfield, host_bounds, info_attributes, nullptr,
                                   read_values};
const DataVTable kSplineVT = {AGES_PCG_DATA_SPLINE, destroy_as<SplineData>, bytes_spline, count_spline, crc_spline,
                              host_bounds, info_attributes, nullptr, read_values};
const DataVTable kVolumeVT = {AGES_PCG_DATA_VOLUME, destroy_as<VolumeData>, bytes_volume, count_one, crc_volume,
                              host_bounds, info_attributes, nullptr, read_values};
const DataVTable kMeshVT = {AGES_PCG_DATA_MESH, destroy_as<MeshData>, bytes_mesh, count_mesh, crc_mesh, host_bounds,
                            info_attributes, nullptr, read_values};
const DataVTable kSurfaceVT = {AGES_PCG_DATA_HOST_SURFACE, destroy_as<HostSurfaceData>, bytes_surface, count_one,
                               crc_surface, host_bounds, info_attributes, nullptr, read_values};
const DataVTable kCompositeVT = {AGES_PCG_DATA_COMPOSITE, destroy_composite, bytes_composite, count_one, crc_composite,
                                 host_bounds, info_attributes, nullptr, read_values};

template <class T>
T* make(ages::Host& host, const Frame& frame, const DataVTable* vt)
{
    T* d = host.create<T>();
    if (!d) return nullptr;
    d->vt = vt;
    d->refs = 0;
    d->crc = 0;
    d->host = host;
    d->frame = frame;
    d->elements.init(host);
    d->domain.init(host);
    d->domain.set_rows(1);
    d->last = selector_none();
    d->seed_quantum = 1.0;
    return d;
}

}  // namespace

PointData* point_data_new(ages::Host& host, const Frame& frame)
{
    PointData* d = make<PointData>(host, frame, &kPointVT);
    if (d) {
        d->points.init(host);
        d->index = nullptr;
    }
    return d;
}
ParamData* param_data_new(ages::Host& host, const Frame& frame) { return make<ParamData>(host, frame, &kParamVT); }
HeightfieldData* heightfield_data_new(ages::Host& host, const Frame& frame)
{
    HeightfieldData* d = make<HeightfieldData>(host, frame, &kHeightfieldVT);
    if (d) {
        d->heights.init(host, AGES_MEM_ASSET);
        d->normals.init(host, AGES_MEM_ASSET);
        d->layer_names.init(host, AGES_MEM_ASSET);
        d->layer_weights.init(host, AGES_MEM_ASSET);
    }
    return d;
}
SplineData* spline_data_new(ages::Host& host, const Frame& frame)
{
    SplineData* d = make<SplineData>(host, frame, &kSplineVT);
    if (d) {
        d->control.init(host, AGES_MEM_ASSET);
        d->reparam.init(host, AGES_MEM_ASSET);
    }
    return d;
}
VolumeData* volume_data_new(ages::Host& host, const Frame& frame)
{
    VolumeData* d = make<VolumeData>(host, frame, &kVolumeVT);
    if (d) {
        d->transform = xform_identity();
        d->half_extents = v3(0, 0, 0);
        d->steepness = 1.0f;
        d->clip = box_everything();
    }
    return d;
}
MeshData* mesh_data_new(ages::Host& host, const Frame& frame)
{
    MeshData* d = make<MeshData>(host, frame, &kMeshVT);
    if (d) {
        d->positions.init(host, AGES_MEM_ASSET);
        d->normals.init(host, AGES_MEM_ASSET);
        d->colors.init(host, AGES_MEM_ASSET);
        d->uvs.init(host, AGES_MEM_ASSET);
        d->indices.init(host, AGES_MEM_ASSET);
    }
    return d;
}
HostSurfaceData* host_surface_data_new(ages::Host& host, const Frame& frame)
{
    static uint64_t created = 0;  // constant-initialised
    HostSurfaceData* d = make<HostSurfaceData>(host, frame, &kSurfaceVT);
    if (d) d->serial = __atomic_add_fetch(&created, 1, __ATOMIC_RELAXED);
    return d;
}
CompositeData* composite_data_new(ages::Host& host, const Frame& frame, uint32_t type)
{
    CompositeData* d = make<CompositeData>(host, frame, &kCompositeVT);
    if (d) {
        d->type = type;
        d->children.init(host);
        d->projection_attributes.init(host);
        d->union_type = 0;
        d->keep_zero_density = 0;
        d->density_function = 0;
        d->projection = ages_pcg_projection_settings{};
    }
    return d;
}
void data_free(Data* d)
{
    if (!d) return;
    ages::Host host = as_pcg(d)->host;
    // Children of an unpublished composite were never referenced by it.
    if (d->vt == &kCompositeVT) static_cast<CompositeData*>(d)->children.clear();
    d->vt->destroy(d, host);
}

bool data_inherit(PcgData* dst, const PcgData* src)
{
    for (uint32_t i = 0; i < src->tags.count; ++i) dst->tags.add(src->tags.ids[i]);
    dst->last = src->last;
    dst->seed_quantum = src->seed_quantum;
    return dst->domain.share_from(src->domain);
}

namespace {

template <class T>
bool copy_array(ages::Array<T>& to, const ages::Array<T>& from)
{
    return to.append(from.data(), from.size());
}

// The fields of its own kind; false when out of memory.
bool copy_fields(Data* to, const Data* from)
{
    switch (data_kind(from)) {
    case AGES_PCG_DATA_PARAM: return true;
    case AGES_PCG_DATA_HEIGHTFIELD: {
        HeightfieldData* d = static_cast<HeightfieldData*>(to);
        const HeightfieldData* s = static_cast<const HeightfieldData*>(from);
        d->transform = s->transform;
        d->nx = s->nx;
        d->ny = s->ny;
        d->sx = s->sx;
        d->sy = s->sy;
        return copy_array(d->heights, s->heights) && copy_array(d->normals, s->normals) &&
               copy_array(d->layer_names, s->layer_names) && copy_array(d->layer_weights, s->layer_weights);
    }
    case AGES_PCG_DATA_SPLINE: {
        SplineData* d = static_cast<SplineData*>(to);
        const SplineData* s = static_cast<const SplineData*>(from);
        d->transform = s->transform;
        d->closed = s->closed;
        d->reparam_steps = s->reparam_steps;
        return copy_array(d->control, s->control) && copy_array(d->reparam, s->reparam);
    }
    case AGES_PCG_DATA_VOLUME: {
        VolumeData* d = static_cast<VolumeData*>(to);
        const VolumeData* s = static_cast<const VolumeData*>(from);
        d->transform = s->transform;
        d->half_extents = s->half_extents;
        d->steepness = s->steepness;
        d->clip = s->clip;
        return true;
    }
    case AGES_PCG_DATA_MESH: {
        MeshData* d = static_cast<MeshData*>(to);
        const MeshData* s = static_cast<const MeshData*>(from);
        d->transform = s->transform;
        return copy_array(d->positions, s->positions) && copy_array(d->normals, s->normals) &&
               copy_array(d->colors, s->colors) && copy_array(d->uvs, s->uvs) && copy_array(d->indices, s->indices);
    }
    case AGES_PCG_DATA_HOST_SURFACE: {
        HostSurfaceData* d = static_cast<HostSurfaceData*>(to);
        const HostSurfaceData* s = static_cast<const HostSurfaceData*>(from);
        d->volume = s->volume;
        d->ray_direction = s->ray_direction;
        d->ray_length = s->ray_length;
        d->layer_mask = s->layer_mask;
        d->query_flags = s->query_flags;
        d->hit_object_name = s->hit_object_name;
        d->serial = s->serial;
        return true;
    }
    case AGES_PCG_DATA_COMPOSITE: {
        CompositeData* d = static_cast<CompositeData*>(to);
        const CompositeData* s = static_cast<const CompositeData*>(from);
        d->union_type = s->union_type;
        d->density_function = s->density_function;
        d->keep_zero_density = s->keep_zero_density;
        d->projection = s->projection;
        return copy_array(d->children, s->children) &&
               copy_array(d->projection_attributes, s->projection_attributes);
    }
    default: return false;
    }
}

}  // namespace

PcgData* data_clone(const Data* from)
{
    if (is_points(from)) return point_data_clone(as_points(from));
    const PcgData* src = as_pcg(from);
    ages::Host host = src->host;
    const Frame& frame = src->frame;
    PcgData* d = nullptr;
    switch (data_kind(from)) {
    case AGES_PCG_DATA_PARAM: d = param_data_new(host, frame); break;
    case AGES_PCG_DATA_HEIGHTFIELD: d = heightfield_data_new(host, frame); break;
    case AGES_PCG_DATA_SPLINE: d = spline_data_new(host, frame); break;
    case AGES_PCG_DATA_VOLUME: d = volume_data_new(host, frame); break;
    case AGES_PCG_DATA_MESH: d = mesh_data_new(host, frame); break;
    case AGES_PCG_DATA_HOST_SURFACE: d = host_surface_data_new(host, frame); break;
    case AGES_PCG_DATA_COMPOSITE:
        d = composite_data_new(host, frame, static_cast<const CompositeData*>(from)->type);
        break;
    default: return nullptr;
    }
    if (!d) return nullptr;
    if (!data_inherit(d, src) || !d->elements.share_from(src->elements) || !copy_fields(d, from)) {
        data_free(d);
        return nullptr;
    }
    return d;
}

PointData* point_data_clone(const PointData* src)
{
    ages::Host host = src->host;
    PointData* d = point_data_new(host, src->frame);
    if (!d) return nullptr;
    if (!d->points.copy_from(src->points) || !d->elements.share_from(src->elements) || !data_inherit(d, src)) {
        data_free(d);
        return nullptr;
    }
    return d;
}

PointData* point_data_gather(const PointData* src, const uint32_t* indices, uint32_t n)
{
    ages::Host host = src->host;
    PointData* d = point_data_new(host, src->frame);
    if (!d) return nullptr;
    const PointArray& s = src->points;
    bool ok = data_inherit(d, src) && d->elements.gather_from(src->elements, indices, n);
    ok = ok && d->points.resize(0);
    // Uniform columns stay uniform.
    if (ok) {
        d->points.transform.fill(s.transform.single());
        d->points.density.fill(s.density.single());
        d->points.bounds_min.fill(s.bounds_min.single());
        d->points.bounds_max.fill(s.bounds_max.single());
        d->points.color.fill(s.color.single());
        d->points.steepness.fill(s.steepness.single());
        d->points.seed.fill(s.seed.single());
        ok = d->points.resize(n);
    }
    for (uint32_t i = 0; ok && i < n; ++i) ok = d->points.set(i, s.get(indices[i]));
    if (!ok) {
        data_free(d);
        return nullptr;
    }
    return d;
}

AccessTarget access(PcgData* d)
{
    AccessTarget t;
    t.points = d->vt->kind == AGES_PCG_DATA_POINT ? &static_cast<PointData*>(d)->points : nullptr;
    t.elements = &d->elements;
    t.data = &d->domain;
    t.frame = &d->frame;
    return t;
}

}  // namespace pcg
}  // namespace ages
