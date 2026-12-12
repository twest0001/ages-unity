// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGVolumeSampler.cpp,
//   Engine/Plugins/PCGInterops/PCGGeometryScriptInterop/Source/PCGGeometryScriptInterop/Private/Elements/PCGMeshSampler.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Points on a voxel lattice inside a volume, and one point per triangle or per
// vertex of a mesh.
#include "epic/nodes/common.hpp"

namespace ages {
namespace pcg {
namespace nodes {
namespace {

/* ---- VOLUME SAMPLER ---------------------------------------------------------- */
enum : uint32_t { VOL_VOLUME, VOL_SHAPE, VOL_OUT };
constexpr PinSpec kVolumePins[] = {pin_in("Volume", AGES_PCG_DATA_SPATIAL, AGES_PCG_PINF_REQUIRED),
                                   pin_in("Bounding Shape", AGES_PCG_DATA_SPATIAL),
                                   pin_out("Out", AGES_PCG_DATA_POINT)};
// 1 host unit voxels (the original's 100 cm). A newly placed node of the original
// has steepness 1.
const ages_pcg_volume_sampler_settings kVolumeDefaults = {{1, 1, 1}, 0, 1.0f};

bool validate_volume(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_volume_sampler_settings*>(p);
    return check_vec(diag, s.voxel_size, "voxel_size") && check_finite(diag, &s.point_steepness, 1, "point_steepness");
}

bool sample_volume_item(TaskCtx& ctx, const Data* volume, PointData* out, bool* too_many)
{
    const auto& s = settings<ages_pcg_volume_sampler_settings>(ctx);
    const Frame frame = frame_of(ctx);
    Box bounds = spatial_bounds(volume);
    const uint32_t shapes = item_count(ctx, VOL_SHAPE);
    if (shapes) {
        Box all = box_empty();
        for (uint32_t i = 0; i < shapes; ++i) all = box_union(all, spatial_bounds(item(ctx, VOL_SHAPE, i)));
        bounds = box_overlap(bounds, all);
    }
    if (!s.unbounded) bounds = box_overlap(bounds, frame.to_c(ctx.cell->bounds));
    const Vec3 voxel = vabs(frame.to_c(s.voxel_size));
    if (!box_valid(bounds) || !(voxel.x > 0 && voxel.y > 0 && voxel.z > 0)) return true;

    const double lo[3] = {dceil(bounds.min.x / voxel.x), dceil(bounds.min.y / voxel.y), dceil(bounds.min.z / voxel.z)};
    const double hi[3] = {dfloor(bounds.max.x / voxel.x), dfloor(bounds.max.y / voxel.y),
                          dfloor(bounds.max.z / voxel.z)};
    double count = 1;
    for (int i = 0; i < 3; ++i) {
        if (!(hi[i] >= lo[i])) return true;
        count *= hi[i] - lo[i] + 1;
        if (lo[i] < -2.0e9 || hi[i] > 2.0e9) *too_many = true;
    }
    if (*too_many || count > double(AGES_PCG_MAX_POINTS_PER_DATA)) {
        *too_many = true;
        return false;
    }

    const Box local = box(voxel * -0.5, voxel * 0.5);
    for (int32_t z = int32_t(lo[2]); z <= int32_t(hi[2]); ++z) {
        for (int32_t y = int32_t(lo[1]); y <= int32_t(hi[1]); ++y) {
            for (int32_t x = int32_t(lo[0]); x <= int32_t(hi[0]); ++x) {
                Xform at = xform_identity();
                at.pos = v3(x * voxel.x, y * voxel.y, z * voxel.z);
                Point p;
                if (!spatial_sample(volume, at, local, &p, nullptr)) continue;
                bool inside = !shapes;
                for (uint32_t i = 0; !inside && i < shapes; ++i) {
                    Point sample;
                    inside = spatial_sample(item(ctx, VOL_SHAPE, i), at, local, &sample, nullptr);
                }
                if (!inside) continue;
                if (!s.unbounded && !point_in_cell(*ctx.cell, *ctx.space, frame.to_h(p.transform.pos))) continue;
                p.seed = compute_seed(x, y, z);
                p.steepness = s.point_steepness;
                p.bounds_min = local.min;
                p.bounds_max = local.max;
                if (!push_point(out, p, nullptr)) return false;
            }
        }
    }
    return true;
}

Step run_volume(TaskCtx& ctx, uint32_t)
{
    bool shapes_ok = true;
    for (uint32_t i = 0; i < item_count(ctx, VOL_SHAPE); ++i)
        shapes_ok = shapes_ok && spatial_samplable(item(ctx, VOL_SHAPE, i));
    for (uint32_t i = 0; i < item_count(ctx, VOL_VOLUME); ++i) {
        const Data* volume = item(ctx, VOL_VOLUME, i);
        if (!(data_kind(volume) & AGES_PCG_DATA_SPATIAL)) continue;
        if (!shapes_ok || !spatial_samplable(volume)) {
            warn(ctx, "a host surface cannot be sampled by the volume sampler");
            continue;
        }
        PointData* out = new_points(ctx, 0);
        if (!out) return out_of_memory(ctx);
        bool too_many = false;
        if (!data_inherit(out, as_pcg(volume)) || !sample_volume_item(ctx, volume, out, &too_many)) {
            data_free(out);
            return too_many ? fail(ctx, "the volume needs too many points") : out_of_memory(ctx);
        }
        out->points.compact();
        if (!publish(ctx, 0, out)) return out_of_memory(ctx);
    }
    return Step::Done;
}

float volume_influence(const void* p, const ages_space&)
{
    const auto& s = *static_cast<const ages_pcg_volume_sampler_settings*>(p);
    return static_cast<float>(0.5 * comp_max(vabs(v3(s.voxel_size.x, s.voxel_size.y, s.voxel_size.z))));
}

/* ---- MESH SAMPLER ------------------------------------------------------------ */
constexpr PinSpec kMeshPins[] = {pin_in("Mesh", AGES_PCG_DATA_MESH, AGES_PCG_PINF_REQUIRED),
                                 pin_out("Out", AGES_PCG_DATA_POINT)};
const ages_pcg_mesh_sampler_settings kMeshDefaults = {AGES_PCG_MESHSAMPLE_ONE_PER_TRIANGLE, 0, 0, 0, 1.0f, 0, 0, 0};

bool validate_mesh(const void* p, const Strings&, DiagSink& diag)
{
    const auto& s = *static_cast<const ages_pcg_mesh_sampler_settings*>(p);
    return check_enum(diag, s.method, AGES_PCG_MESHSAMPLE_ONE_PER_VERTEX, "method") &&
           check_enum(diag, s.flags, 7, "flags") && check_enum(diag, s.color_channel, 3, "color_channel") &&
           check_finite(diag, &s.point_steepness, 1, "point_steepness");
}

// A frame whose up is the normal (canonical).
Quat rotation_from_up(Vec3 up)
{
    const Vec3 reference = dabs(up.z) < 1.0 - 1e-4 ? v3(0, 0, 1) : v3(0, 1, 0);
    const Vec3 forward = normalize(cross(up, reference), v3(0, 1, 0));
    return qfrom_axes(cross(forward, up), forward, up);
}

struct MeshView {
    const MeshData* m;
    Frame frame;
    bool mirrored;

    Vec3 position(uint32_t v) const { return xpoint(m->transform, m->positions[v]); }
    Vec3 vertex_normal(uint32_t v) const
    {
        return normalize(qrotate(m->transform.rot, m->normals[v] * safe_recip(m->transform.scale)), v3(0, 0, 1));
    }
    // Area-weighted face normal. Vertex normals decide the side; without them,
    // triangles wound clockwise as the host sees them face out.
    Vec3 face_normal(uint32_t t) const
    {
        const uint32_t *ix = &m->indices[3 * t];
        const Vec3 a = frame.to_h(position(ix[0]));
        Vec3 n = frame.to_c(cross(frame.to_h(position(ix[1])) - a, frame.to_h(position(ix[2])) - a));
        if (!m->normals.empty()) {
            if (dot(n, vertex_normal(ix[0]) + vertex_normal(ix[1]) + vertex_normal(ix[2])) < 0) n = -n;
        } else if (mirrored) {
            n = -n;
        }
        return n;
    }
    Vec4 color(uint32_t v) const { return m->colors.empty() ? Vec4{1, 1, 1, 1} : m->colors[v]; }
};

Point mesh_point(const TaskCtx& ctx, const PointData* out, Vec3 position, Vec3 normal, Vec4 color)
{
    const auto& s = settings<ages_pcg_mesh_sampler_settings>(ctx);
    const double centimetre = units_per_cm(*ctx.space);
    Point p = default_point();
    p.transform.pos = position;
    p.transform.rot = rotation_from_up(normalize(normal, v3(0, 0, 1)));
    p.bounds_min = v3s(-centimetre);
    p.bounds_max = v3s(centimetre);
    p.color = color;
    p.steepness = s.point_steepness;
    if (s.flags & AGES_PCG_MESHSAMPLE_COLOR_AS_DENSITY) {
        const double channels[4] = {color.x, color.y, color.z, color.w};
        p.density = float(channels[s.color_channel]);
    }
    p.seed = seed_from_position(position, out->seed_quantum);
    return p;
}

bool sample_vertices(const TaskCtx& ctx, const MeshView& view, PointData* out)
{
    const MeshData* m = view.m;
    ages::Array<Vec3> normals;
    normals.init(*ctx.host, AGES_MEM_TEMP);
    if (m->normals.empty()) {
        if (!normals.resize(m->positions.size())) return false;
        for (uint32_t v = 0; v < normals.size(); ++v) normals[v] = v3(0, 0, 0);
        for (uint32_t t = 0; t < m->indices.size() / 3; ++t) {
            const Vec3 n = view.face_normal(t);
            for (uint32_t k = 0; k < 3; ++k) {
                Vec3& sum = normals[m->indices[3 * t + k]];
                sum = sum + n;
            }
        }
    }
    for (uint32_t v = 0; v < m->positions.size(); ++v) {
        const Vec3 n = m->normals.empty() ? normals[v] : view.vertex_normal(v);
        if (!push_point(out, mesh_point(ctx, out, view.position(v), n, view.color(v)), nullptr)) return false;
    }
    return true;
}

bool sample_triangles(const TaskCtx& ctx, const MeshView& view, PointData* out)
{
    const auto& s = settings<ages_pcg_mesh_sampler_settings>(ctx);
    const MeshData* m = view.m;
    uint32_t uv_name = 0, id_name = 0;
    if (s.flags & AGES_PCG_MESHSAMPLE_EXTRACT_UV) uv_name = s.uv_name ? s.uv_name : ctx.strings->intern("UV");
    if (s.flags & AGES_PCG_MESHSAMPLE_TRIANGLE_IDS)
        id_name = s.triangle_id_name ? s.triangle_id_name : ctx.strings->intern("TriangleId");
    if (uv_name && out->elements.ensure(uv_name, AGES_PCG_ATTR_VEC2, out->frame) < 0) return false;
    if (id_name && out->elements.ensure(id_name, AGES_PCG_ATTR_I32, out->frame) < 0) return false;
    const bool has_uvs = uv_name && s.uv_channel == 0 && !m->uvs.empty();

    AttrRow attrs;
    attrs.init(*ctx.host);
    for (uint32_t t = 0; t < m->indices.size() / 3; ++t) {
        const uint32_t* ix = &m->indices[3 * t];
        const Vec3 center = (view.position(ix[0]) + view.position(ix[1]) + view.position(ix[2])) / 3.0;
        const Vec4 a = view.color(ix[0]), b = view.color(ix[1]), c = view.color(ix[2]);
        const double third = 1.0 / 3.0;
        const Vec4 color = {(a.x + b.x + c.x) * third, (a.y + b.y + c.y) * third, (a.z + b.z + c.z) * third,
                            (a.w + b.w + c.w) * third};
        attrs.clear();
        if (has_uvs) {
            const Vec2 u = m->uvs[ix[0]], v = m->uvs[ix[1]], w = m->uvs[ix[2]];
            const Vec4 uv = {(u.x + v.x + w.x) * third, (u.y + v.y + w.y) * third, 0, 0};
            if (!attrs.set(uv_name, value_vec(AGES_PCG_ATTR_VEC2, uv))) return false;
        }
        if (id_name && !attrs.set(id_name, value_i32(int32_t(t)))) return false;
        if (!push_point(out, mesh_point(ctx, out, center, view.face_normal(t), color), &attrs)) return false;
    }
    return true;
}

Step run_mesh(TaskCtx& ctx, uint32_t)
{
    const auto& s = settings<ages_pcg_mesh_sampler_settings>(ctx);
    if ((s.flags & AGES_PCG_MESHSAMPLE_EXTRACT_UV) && s.uv_channel != 0)
        warn(ctx, "meshes carry one UV set; use UV channel 0");
    for (uint32_t i = 0; i < item_count(ctx, 0); ++i) {
        const Data* d = item(ctx, 0, i);
        if (data_kind(d) != AGES_PCG_DATA_MESH) continue;
        const MeshData* m = static_cast<const MeshData*>(d);
        const Vec3 scale = m->transform.scale;
        const MeshView view = {m, frame_of(ctx), scale.x * scale.y * scale.z < 0};
        PointData* out = new_points(ctx, 0);
        if (!out) return out_of_memory(ctx);
        bool ok = data_inherit(out, as_pcg(d));
        ok = ok && (s.method == AGES_PCG_MESHSAMPLE_ONE_PER_VERTEX ? sample_vertices(ctx, view, out)
                                                                   : sample_triangles(ctx, view, out));
        if (!ok) {
            data_free(out);
            return out_of_memory(ctx);
        }
        out->points.compact();
        if (!publish(ctx, 0, out)) return out_of_memory(ctx);
    }
    return Step::Done;
}

}  // namespace

void add_volume_mesh_nodes(NodeRegistry& r)
{
    NodeKind k = make_kind(AGES_PCG_NODE_VOLUME_SAMPLER, "VolumeSampler", NODE_CONTENT_CRC, kVolumePins);
    k.settings_size = sizeof kVolumeDefaults;
    k.default_settings = &kVolumeDefaults;
    k.validate = &validate_volume;
    k.influence = &volume_influence;
    k.run_slice = &run_volume;
    r.add(k);

    k = make_kind(AGES_PCG_NODE_MESH_SAMPLER, "MeshSampler", NODE_CONTENT_CRC, kMeshPins);
    k.settings_size = sizeof kMeshDefaults;
    k.default_settings = &kMeshDefaults;
    k.validate = &validate_mesh;
    k.run_slice = &run_mesh;
    r.add(k);
}

}  // namespace nodes
}  // namespace pcg
}  // namespace ages
