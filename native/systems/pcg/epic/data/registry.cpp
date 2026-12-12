// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Data/PCGLandscapeData.cpp, PCGSplineData.cpp,
//   PCGVolumeData.cpp, PCGPrimitiveData.cpp, ../Grid/PCGLandscapeCache.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Data items built from host sources. Descriptors are checked before anything is
// allocated; every array is copied into canonical axes.
#include "epic/data/data.hpp"
#include "epic/data/spatial.hpp"

namespace ages {
namespace pcg {

namespace {

constexpr uint64_t kMaxElements = AGES_PCG_MAX_POINTS_PER_DATA;

bool view_ok(const ages_cview& v, uint64_t count, uint64_t element)
{
    return v.data && v.count >= count && v.stride >= element;
}
template <class T>
T view_get(const ages_cview& v, uint64_t i)
{
    T out;
    memcpy(&out, static_cast<const uint8_t*>(v.data) + i * v.stride, sizeof(T));
    return out;
}
bool finite3(Vec3 v) { return dfinite(v.x) && dfinite(v.y) && dfinite(v.z); }
bool finite_quat(Quat q) { return dfinite(q.x) && dfinite(q.y) && dfinite(q.z) && dfinite(q.w); }
bool finite_xform(const Xform& t) { return finite3(t.pos) && finite3(t.scale) && finite_quat(t.rot); }
Vec3 v3f(ages_vec3 v) { return v3(v.x, v.y, v.z); }

bool columns_ok(const ages_pcg_attr_column* columns, uint32_t count, uint64_t rows)
{
    if (count && !columns) return false;
    if (count > 1024) return false;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_pcg_attr_column& c = columns[i];
        if (!attr_type_valid(c.type)) return false;
        const uint64_t size = c.type == AGES_PCG_ATTR_STRING ? sizeof(char*) : attr_type_size(c.type);
        if (rows && !view_ok(c.data, rows, size)) return false;
    }
    return true;
}

bool import_columns(AttrTable& table, const ages_pcg_attr_column* columns, uint32_t count, uint32_t rows,
                    const SourceBuild& b, const Frame& frame)
{
    if (!table.set_rows(rows)) return false;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_pcg_attr_column& c = columns[i];
        const int32_t col = table.create(c.name_id, c.type, value_default(c.type));
        if (col < 0) return false;
        for (uint32_t r = 0; r < rows; ++r) {
            Value v;
            if (c.type == AGES_PCG_ATTR_STRING) {
                const char* text = view_get<const char*>(c.data, r);
                v = value_default(c.type);
                v.u = b.strings && text ? b.strings->intern(text) : 0;
            } else {
                v = value_load(c.type, static_cast<const uint8_t*>(c.data.data) + uint64_t(r) * c.data.stride);
            }
            if (!table.set(col, r, v, frame)) return false;
        }
    }
    return true;
}

bool build_ok(const SourceBuild& b)
{
    return b.host && b.space && finite_xform(b.transform);
}
template <class T>
T* started(T* d, const SourceBuild& b)
{
    if (!d) return nullptr;
    d->tags = b.tags;
    d->seed_quantum = default_seed_quantum(*b.space);
    return d;
}
ages_result finish(PcgData* d, bool ok, Data** out)
{
    if (!ok) {
        data_free(d);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    *out = d;
    return AGES_OK;
}

ages_result make_heightfield(const SourceBuild& b, const ages_pcg_heightfield_desc& d, Data** out)
{
    const uint64_t n = uint64_t(d.samples_x) * d.samples_y;
    if (!out || !build_ok(b) || d.samples_x < 2 || d.samples_y < 2 || n > (1u << 26) || !(d.spacing_x > 0) ||
        !(d.spacing_y > 0) || !dfinite(d.spacing_x) || !dfinite(d.spacing_y) || !dfinite(d.height_scale) ||
        !view_ok(d.heights, n, sizeof(float)) || (d.normals.data && !view_ok(d.normals, n, sizeof(ages_vec3))) ||
        d.layer_count > 64 || (d.layer_count && !d.layers))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t l = 0; l < d.layer_count; ++l) {
        const ages_pcg_hf_layer& layer = d.layers[l];
        if (layer.format == AGES_PCG_HF_LAYER_U8 ? !view_ok(layer.weights, n, 1)
                                                 : (layer.format != AGES_PCG_HF_LAYER_F32 ||
                                                    !view_ok(layer.weights, n, sizeof(float))))
            return AGES_ERR_INVALID_ARG;
    }
    for (uint64_t i = 0; i < n; ++i)
        if (!dfinite(view_get<float>(d.heights, i))) return AGES_ERR_INVALID_ARG;

    const Frame frame = Frame::from_space(*b.space);
    HeightfieldData* h = started(heightfield_data_new(*b.host, frame), b);
    if (!h) return AGES_ERR_OUT_OF_MEMORY;
    h->transform = frame.to_c(b.transform);
    h->nx = d.samples_x;
    h->ny = d.samples_y;
    h->sx = d.spacing_x;
    h->sy = d.spacing_y;
    bool ok = h->heights.resize(uint32_t(n)) && h->normals.resize(uint32_t(n)) &&
              h->layer_names.resize(d.layer_count) && h->layer_weights.resize(uint32_t(n * d.layer_count));
    for (uint64_t i = 0; ok && i < n; ++i)
        h->heights[uint32_t(i)] = double(view_get<float>(d.heights, i)) * d.height_scale;
    for (uint32_t j = 0; ok && j < h->ny; ++j) {
        for (uint32_t i = 0; i < h->nx; ++i) {
            const uint32_t at = j * h->nx + i;
            if (d.normals.data) {  // world space already
                h->normals[at] = normalize(frame.to_c(v3f(view_get<ages_vec3>(d.normals, at))), v3(0, 0, 1));
                continue;
            }
            const uint32_t i0 = i ? i - 1 : i, i1 = i + 1 < h->nx ? i + 1 : i;
            const uint32_t j0 = j ? j - 1 : j, j1 = j + 1 < h->ny ? j + 1 : j;
            const double dx = (h->heights[j * h->nx + i1] - h->heights[j * h->nx + i0]) / ((i1 - i0) * h->sx);
            const double dy = (h->heights[j1 * h->nx + i] - h->heights[j0 * h->nx + i]) / ((j1 - j0) * h->sy);
            const Vec3 local = v3(-dx, -dy, 1.0) * safe_recip(h->transform.scale);
            h->normals[at] = normalize(qrotate(h->transform.rot, local), v3(0, 0, 1));
        }
    }
    for (uint32_t l = 0; ok && l < d.layer_count; ++l) {
        h->layer_names[l] = d.layers[l].name_id;
        float* w = h->layer_weights.data() + size_t(l) * n;
        for (uint64_t i = 0; i < n; ++i)
            w[i] = d.layers[l].format == AGES_PCG_HF_LAYER_U8
                       ? float(view_get<uint8_t>(d.layers[l].weights, i)) / 255.0f
                       : view_get<float>(d.layers[l].weights, i);
    }
    return finish(h, ok, out);
}

ages_result make_spline(const SourceBuild& b, const ages_pcg_spline_desc& d, Data** out)
{
    if (!out || !build_ok(b) || d.point_count < 2 || d.point_count > (1u << 20) || !d.points ||
        !columns_ok(d.point_attributes, d.point_attribute_count, d.point_count))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < d.point_count; ++i) {
        const ages_pcg_spline_point& p = d.points[i];
        if (!finite3(p.position) || !finite3(p.arrive_tangent) || !finite3(p.leave_tangent) || !finite3(p.scale) ||
            !finite_quat(p.rotation) || p.interp < AGES_PCG_INTERP_CURVE || p.interp > AGES_PCG_INTERP_CONSTANT)
            return AGES_ERR_INVALID_ARG;
    }
    const Frame frame = Frame::from_space(*b.space);
    SplineData* s = started(spline_data_new(*b.host, frame), b);
    if (!s) return AGES_ERR_OUT_OF_MEMORY;
    s->transform = frame.to_c(b.transform);
    s->closed = d.closed != 0;
    bool ok = s->control.resize(d.point_count);
    for (uint32_t i = 0; ok && i < d.point_count; ++i) {
        const ages_pcg_spline_point& p = d.points[i];
        SplinePoint& c = s->control[i];
        c.position = frame.to_c(p.position);
        c.arrive = frame.to_c(p.arrive_tangent);
        c.leave = frame.to_c(p.leave_tangent);
        c.rotation = qnormalize(frame.to_c(p.rotation));
        c.scale = frame.scale_to_c(p.scale);
        c.interp = p.interp;
    }
    ok = ok && spline_build_reparam(s) &&
         import_columns(s->elements, d.point_attributes, d.point_attribute_count, d.point_count, b, frame);
    return finish(s, ok, out);
}

ages_result make_volume(const SourceBuild& b, const ages_pcg_volume_desc& d, Data** out)
{
    if (!out || !build_ok(b) || !finite3(d.half_extents) || !(d.steepness >= 0 && d.steepness <= 1))
        return AGES_ERR_INVALID_ARG;
    const Frame frame = Frame::from_space(*b.space);
    VolumeData* v = started(volume_data_new(*b.host, frame), b);
    if (!v) return AGES_ERR_OUT_OF_MEMORY;
    v->transform = frame.to_c(b.transform);
    v->half_extents = vabs(frame.scale_to_c(d.half_extents));
    v->steepness = d.steepness;
    return finish(v, true, out);
}

ages_result make_mesh(const SourceBuild& b, const ages_pcg_mesh_desc& d, Data** out)
{
    const uint64_t nv = d.positions.count, ni = d.indices.count;
    if (!out || !build_ok(b) || nv == 0 || nv > (1u << 24) || ni % 3 != 0 || ni > (1u << 26) ||
        !view_ok(d.positions, nv, sizeof(ages_vec3)) || (ni && !view_ok(d.indices, ni, 4)) ||
        (d.normals.data && !view_ok(d.normals, nv, sizeof(ages_vec3))) ||
        (d.colors.data && !view_ok(d.colors, nv, 16)) || (d.uv0.data && !view_ok(d.uv0, nv, 8)) ||
        !columns_ok(d.vertex_attributes, d.vertex_attribute_count, nv))
        return AGES_ERR_INVALID_ARG;
    for (uint64_t i = 0; i < ni; ++i)
        if (view_get<uint32_t>(d.indices, i) >= nv) return AGES_ERR_INVALID_ARG;
    for (uint64_t i = 0; i < nv; ++i)
        if (!finite3(v3f(view_get<ages_vec3>(d.positions, i)))) return AGES_ERR_INVALID_ARG;

    const Frame frame = Frame::from_space(*b.space);
    MeshData* m = started(mesh_data_new(*b.host, frame), b);
    if (!m) return AGES_ERR_OUT_OF_MEMORY;
    m->transform = frame.to_c(b.transform);
    bool ok = m->positions.resize(uint32_t(nv)) && m->indices.resize(uint32_t(ni)) &&
              (!d.normals.data || m->normals.resize(uint32_t(nv))) &&
              (!d.colors.data || m->colors.resize(uint32_t(nv))) && (!d.uv0.data || m->uvs.resize(uint32_t(nv)));
    for (uint32_t i = 0; ok && i < nv; ++i) {
        m->positions[i] = frame.to_c(v3f(view_get<ages_vec3>(d.positions, i)));
        if (d.normals.data) m->normals[i] = normalize(frame.to_c(v3f(view_get<ages_vec3>(d.normals, i))), v3(0, 0, 1));
        if (d.colors.data) {
            float c[4];
            memcpy(c, static_cast<const uint8_t*>(d.colors.data) + uint64_t(i) * d.colors.stride, sizeof c);
            m->colors[i] = Vec4{c[0], c[1], c[2], c[3]};
        }
        if (d.uv0.data) {
            float uv[2];
            memcpy(uv, static_cast<const uint8_t*>(d.uv0.data) + uint64_t(i) * d.uv0.stride, sizeof uv);
            m->uvs[i] = Vec2{uv[0], uv[1]};
        }
    }
    for (uint32_t i = 0; ok && i < ni; ++i) m->indices[i] = view_get<uint32_t>(d.indices, i);
    ok = ok && import_columns(m->elements, d.vertex_attributes, d.vertex_attribute_count, uint32_t(nv), b, frame);
    return finish(m, ok, out);
}

ages_result make_points(const SourceBuild& b, const ages_pcg_points_desc& d, Data** out)
{
    const uint64_t n = d.points.count;
    if (!out || !build_ok(b) || n > kMaxElements || (n && !view_ok(d.points, n, sizeof(ages_pcg_point))) ||
        !columns_ok(d.attributes, d.attribute_count, n))
        return AGES_ERR_INVALID_ARG;
    for (uint64_t i = 0; i < n; ++i) {
        const ages_pcg_point p = view_get<ages_pcg_point>(d.points, i);
        if (!finite_xform(p.transform) || !finite3(p.bounds_min) || !finite3(p.bounds_max)) return AGES_ERR_INVALID_ARG;
    }
    const Frame frame = Frame::from_space(*b.space);
    PointData* pd = started(point_data_new(*b.host, frame), b);
    if (!pd) return AGES_ERR_OUT_OF_MEMORY;
    bool ok = true;
    for (uint64_t i = 0; ok && i < n; ++i) {
        const ages_pcg_point s = view_get<ages_pcg_point>(d.points, i);
        Point p;
        p.transform = s.transform;
        p.bounds_min = s.bounds_min;
        p.bounds_max = s.bounds_max;
        p.color = Vec4{s.color[0], s.color[1], s.color[2], s.color[3]};
        p.density = s.density;
        p.steepness = s.steepness;
        p.seed = s.seed;
        ok = pd->points.push(p);
    }
    ok = ok && import_columns(pd->elements, d.attributes, d.attribute_count, uint32_t(n), b, frame);
    return finish(pd, ok, out);
}

ages_result make_params(const SourceBuild& b, const ages_pcg_params_desc& d, Data** out)
{
    if (!out || !b.host || !b.space || (d.column_count && !d.columns)) return AGES_ERR_INVALID_ARG;
    const uint64_t rows = d.column_count ? d.columns[0].data.count : 0;
    if (rows > (1u << 20) || !columns_ok(d.columns, d.column_count, rows)) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < d.column_count; ++i)
        if (d.columns[i].data.count != rows) return AGES_ERR_INVALID_ARG;
    const Frame frame = Frame::from_space(*b.space);
    ParamData* p = started(param_data_new(*b.host, frame), b);
    if (!p) return AGES_ERR_OUT_OF_MEMORY;
    const bool ok = import_columns(p->elements, d.columns, d.column_count, uint32_t(rows), b, frame);
    return finish(p, ok, out);
}

}  // namespace

void register_data_kinds(DataRegistry& r)
{
    r.heightfield = make_heightfield;
    r.spline = make_spline;
    r.volume = make_volume;
    r.mesh = make_mesh;
    r.points = make_points;
    r.params = make_params;
}

}  // namespace pcg
}  // namespace ages
