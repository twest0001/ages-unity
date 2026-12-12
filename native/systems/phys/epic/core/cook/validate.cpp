// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Convex.h, TriangleMeshImplicitObject.h,
//           HeightField.h (loading)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// OWN LOGIC: blobs are untrusted. Every offset, count and index is checked against
// the payload before anything dereferences it, then the hash.

#include "../convex/convex_data.hpp"
#include "../heightfield/heightfield_data.hpp"
#include "systems/phys/common/dmath64.hpp"
#include "../mesh/mesh_data.hpp"
#include "blob.hpp"
#include "cook.hpp"

namespace ages {
namespace phys {
namespace {

constexpr Real kHuge = Real(1e12);
// Volume (cm^3) and unit-density inertia (cm^5) grow as size^3 and size^5: a 4 m
// hull already has inertia near 1e12. They only need to be finite and positive.
constexpr Real kHugeMass = Real(1e30);

struct Payload {
    const uint8_t* data;
    uint64_t size;
    // count elements of elem bytes at offset, aligned and inside the payload.
    bool section(uint32_t offset, uint64_t count, uint64_t elem, uint32_t align) const
    {
        return offset % align == 0 && offset <= size && count <= (size - offset) / elem;
    }
};

bool finite(Real v) { return v > -kHuge && v < kHuge; }
bool finite(const Vec3& v) { return finite(v.x) && finite(v.y) && finite(v.z); }
bool finite(const Vec3f& v) { return finite(Vec3(v)); }
bool finite(const AABB3& b)
{
    return finite(b.min) && finite(b.max) && b.min.x <= b.max.x && b.min.y <= b.max.y && b.min.z <= b.max.z;
}

bool check_convex(const Payload& p)
{
    if (p.size < sizeof(ConvexData)) return false;
    const ConvexData& c = *reinterpret_cast<const ConvexData*>(p.data);
    if (c.vertex_count < 4 || c.vertex_count > 255 || c.face_count < 4 || c.face_count > 512 ||
        c.face_index_count < 12 || c.face_index_count > 4096) {
        return false;
    }
    if (!p.section(c.vertices_offset, c.vertex_count, sizeof(Vec3f), 4) ||
        !p.section(c.planes_offset, c.face_count, sizeof(ConvexPlane), 4) ||
        !p.section(c.faces_offset, c.face_count, sizeof(ConvexFace), 2) ||
        !p.section(c.indices_offset, c.face_index_count, 1, 1) ||
        !p.section(c.vertex_planes_offset, uint64_t(c.vertex_count) * 3, 1, 1)) {
        return false;
    }
    if (!(c.margin >= 0 && c.margin < kHuge) || !(c.volume > 0 && c.volume < kHugeMass) || !finite(c.center_of_mass) ||
        !finite(c.bounds) || !(c.inertia.x > 0 && c.inertia.y > 0 && c.inertia.z > 0) ||
        !(c.inertia.x < kHugeMass && c.inertia.y < kHugeMass && c.inertia.z < kHugeMass)) {
        return false;
    }
    const Rotation3& q = c.rotation_of_mass;
    if (!(dm::abs(q.size_squared() - 1) < Real(1e-3))) return false;
    for (uint32_t i = 0; i < c.vertex_count; ++i) {
        if (!finite(c.vertices()[i])) return false;
    }
    for (uint32_t i = 0; i < c.face_count; ++i) {
        const ConvexPlane& plane = c.planes()[i];
        const Vec3 n(plane.n);
        if (!(dm::abs(n.size_squared() - 1) < Real(1e-2)) || !finite(Real(plane.d))) return false;
        const ConvexFace& f = c.faces()[i];
        if (f.count < 3 || uint32_t(f.first) + f.count > c.face_index_count) return false;
    }
    for (uint32_t i = 0; i < c.face_index_count; ++i) {
        if (c.indices()[i] >= c.vertex_count) return false;
    }
    for (uint32_t i = 0; i < c.vertex_count * 3; ++i) {
        if (c.vertex_planes()[i] >= c.face_count) return false;
    }
    return true;
}

bool check_mesh(const Payload& p)
{
    if (p.size < sizeof(MeshData)) return false;
    const MeshData& m = *reinterpret_cast<const MeshData*>(p.data);
    if (m.vertex_count < 3 || m.vertex_count > 50331648u || m.triangle_count < 1 || m.triangle_count > 16777216u ||
        m.node_count < 1 || m.node_count > 2 * m.triangle_count || (m.flags & ~(kMeshWideIndices | kMeshCullBackfaces))) {
        return false;
    }
    const uint64_t index_count = uint64_t(m.triangle_count) * 3;
    const uint32_t width = (m.flags & kMeshWideIndices) ? 4 : 2;
    if (!p.section(m.vertices_offset, m.vertex_count, sizeof(Vec3f), 4) ||
        !p.section(m.indices_offset, index_count, width, width) ||
        !p.section(m.nodes_offset, m.node_count, sizeof(MeshNode), 4) ||
        !p.section(m.leaf_offset, m.triangle_count, 4, 4) || !p.section(m.adjacency_offset, index_count, 4, 4) ||
        (m.materials_offset && !p.section(m.materials_offset, m.triangle_count, 2, 2))) {
        return false;
    }
    if (!finite(m.bounds)) return false;
    for (uint32_t i = 0; i < m.vertex_count; ++i) {
        if (!finite(m.vertices()[i])) return false;
    }
    for (uint32_t i = 0; i < uint32_t(index_count); ++i) {
        if (m.index(i) >= m.vertex_count) return false;
        const int32_t a = m.adjacency()[i];
        if (a < -1 || a >= int32_t(m.triangle_count)) return false;
    }
    for (uint32_t i = 0; i < m.triangle_count; ++i) {
        if (m.leaf_triangles()[i] >= m.triangle_count) return false;
    }
    // The cook writes children in node order, so a valid tree numbers them this way.
    uint32_t next_child = 1;
    for (uint32_t i = 0; i < m.node_count; ++i) {
        const MeshNode& n = m.nodes()[i];
        if (!finite(n.min) || !finite(n.max)) return false;
        if (n.count == 0) {
            if (i >= next_child || n.first != next_child || next_child + 2 > m.node_count) return false;
            next_child += 2;
        } else if (uint64_t(n.first) + n.count > m.triangle_count || n.count > 16) {
            return false;
        }
    }
    return next_child == m.node_count;
}

bool check_height_field(const Payload& p)
{
    if (p.size < sizeof(HeightFieldData)) return false;
    const HeightFieldData& h = *reinterpret_cast<const HeightFieldData*>(p.data);
    if (h.cols < 2 || h.cols > 8193 || h.rows < 2 || h.rows > 8193 || h.level_count > kHeightFieldMaxLevels ||
        (h.flags & ~kHeightFieldCullBackfaces)) {
        return false;
    }
    const uint32_t cx = h.cols - 1, cy = h.rows - 1;
    // The walk starts at a single root block.
    if (HeightFieldData::blocks(cx, h.level_count) != 1 || HeightFieldData::blocks(cy, h.level_count) != 1) return false;
    if (!(h.col_spacing > 0 && h.col_spacing < kHuge) || !(h.row_spacing > 0 && h.row_spacing < kHuge) ||
        !finite(h.height_min) || !(h.height_scale > 0 && h.height_scale < kHuge) || !finite(h.origin) ||
        !finite(h.bounds)) {
        return false;
    }
    const Vec3 axes[3] = {h.axis_x, h.axis_y, h.axis_z};
    for (int32_t i = 0; i < 3; ++i) {
        if (!finite(axes[i]) || !(dm::abs(axes[i].size_squared() - 1) < Real(1e-3)) ||
            !(dm::abs(Vec3::dot(axes[i], axes[(i + 1) % 3])) < Real(1e-3))) {
            return false;
        }
    }
    if (!p.section(h.heights_offset, uint64_t(h.cols) * h.rows, 2, 2) ||
        (h.materials_offset && !p.section(h.materials_offset, uint64_t(cx) * cy, 1, 1))) {
        return false;
    }
    for (uint32_t l = 1; l <= h.level_count; ++l) {
        const uint64_t count = uint64_t(HeightFieldData::blocks(cx, l)) * HeightFieldData::blocks(cy, l);
        if (!p.section(h.level_offset[l - 1], count, sizeof(HeightRange), 2)) return false;
    }
    return true;
}

}  // namespace

ages_result geometry_blob_open(const ages_host_api* api, const void* blob, uint64_t size, GeometryView& out)
{
    out = GeometryView{};
    if (!api || !blob || (reinterpret_cast<uintptr_t>(blob) & 15) != 0) return AGES_ERR_INVALID_ARG;
    if (size < sizeof(core::BlobHeader)) return AGES_ERR_CORRUPT_DATA;
    core::BlobHeader h;
    memcpy(&h, blob, sizeof h);
    if (h.magic != core::kBlobMagic) return AGES_ERR_CORRUPT_DATA;
    if (h.kind != core::kBlobConvex && h.kind != core::kBlobMesh && h.kind != core::kBlobHeightField) {
        return AGES_ERR_CORRUPT_DATA;
    }
    const uint32_t version = h.kind == core::kBlobConvex ? core::kConvexCookVersion
                             : h.kind == core::kBlobMesh ? core::kMeshCookVersion
                                                         : core::kHeightFieldCookVersion;
    if (h.cook_version != version) return AGES_ERR_VERSION;
    if (h.flags != core::kBlobFlagCentimetres || h.payload_size != size - sizeof h || h.payload_size % 16 != 0) {
        return AGES_ERR_CORRUPT_DATA;
    }
    const Payload p = {static_cast<const uint8_t*>(blob) + sizeof h, h.payload_size};
    if (core::fnv1a64(p.data, p.size) != h.hash) return AGES_ERR_CORRUPT_DATA;

    out.data = p.data;
    out.content_hash = h.hash;
    out.mass.inertia_tensor_diagonal = Vec3();
    out.mass.rotation_of_mass = Rotation3();
    out.mass.center_of_mass = Vec3();
    out.mass.volume = 0;
    out.mass.mass = 0;
    if (h.kind == core::kBlobConvex) {
        if (!check_convex(p)) return AGES_ERR_CORRUPT_DATA;
        const ConvexData& c = *reinterpret_cast<const ConvexData*>(p.data);
        out.type = GeomType::Convex;
        out.vertex_count = c.vertex_count;
        out.face_count = c.face_count;
        out.margin = c.margin;
        out.bounds = c.bounds;
        out.mass.volume = c.volume;
        out.mass.mass = c.volume;
        out.mass.center_of_mass = c.center_of_mass;
        out.mass.inertia_tensor_diagonal = c.inertia;
        out.mass.rotation_of_mass = c.rotation_of_mass;
    } else if (h.kind == core::kBlobMesh) {
        if (!check_mesh(p)) return AGES_ERR_CORRUPT_DATA;
        const MeshData& m = *reinterpret_cast<const MeshData*>(p.data);
        out.type = GeomType::TriangleMesh;
        out.geom_flags = (m.flags & kMeshCullBackfaces) ? kGeomFlagCullBackfaceRays : 0;
        out.vertex_count = m.vertex_count;
        out.face_count = m.triangle_count;
        out.bounds = m.bounds;
    } else {
        if (!check_height_field(p)) return AGES_ERR_CORRUPT_DATA;
        const HeightFieldData& f = *reinterpret_cast<const HeightFieldData*>(p.data);
        out.type = GeomType::HeightField;
        out.geom_flags = (f.flags & kHeightFieldCullBackfaces) ? kGeomFlagCullBackfaceRays : 0;
        out.vertex_count = f.cols * f.rows;
        out.face_count = (f.cols - 1) * (f.rows - 1);
        out.bounds = f.bounds;
    }
    return AGES_OK;
}

void geometry_blob_close(const ages_host_api*, GeometryView& view) { view = GeometryView{}; }

ages_result geometry_triangles(const GeometryView& view, Vec3f* points, uint32_t* indices, uint32_t* out_point_count,
                               uint32_t* out_index_count)
{
    if (!view.data || !out_point_count || !out_index_count) return AGES_ERR_INVALID_ARG;
    uint32_t np = 0, ni = 0;
    switch (view.type) {
    case GeomType::Convex: {
        const ConvexData& c = *static_cast<const ConvexData*>(view.data);
        np = c.vertex_count;
        for (uint32_t i = 0; points && i < np; ++i) points[i] = c.vertices()[i];
        for (uint32_t f = 0; f < c.face_count; ++f) {
            const ConvexFace face = c.faces()[f];
            for (uint32_t i = 1; i + 1 < face.count; ++i) {
                if (indices) {
                    indices[ni] = c.indices()[face.first];
                    indices[ni + 1] = c.indices()[face.first + i];
                    indices[ni + 2] = c.indices()[face.first + i + 1];
                }
                ni += 3;
            }
        }
        break;
    }
    case GeomType::TriangleMesh: {
        const MeshData& m = *static_cast<const MeshData*>(view.data);
        np = m.vertex_count;
        ni = m.triangle_count * 3;
        for (uint32_t i = 0; points && i < np; ++i) points[i] = m.vertices()[i];
        for (uint32_t i = 0; indices && i < ni; ++i) indices[i] = m.index(i);
        break;
    }
    case GeomType::HeightField: {
        const HeightFieldData& h = *static_cast<const HeightFieldData*>(view.data);
        const uint32_t cx = h.cols - 1, cy = h.rows - 1;
        np = h.cols * h.rows;
        for (uint32_t y = 0; points && y < h.rows; ++y) {
            for (uint32_t x = 0; x < h.cols; ++x) {
                points[y * h.cols + x] =
                    Vec3f(h.to_local(Vec3(Real(x) * h.col_spacing, Real(y) * h.row_spacing, h.height(x, y))));
            }
        }
        for (uint32_t cell = 0; cell < cx * cy; ++cell) {
            if (h.materials() && h.materials()[cell] == kHeightFieldHole) continue;
            const uint32_t p00 = cell / cx * h.cols + cell % cx;
            const uint32_t p10 = p00 + 1, p01 = p00 + h.cols, p11 = p01 + 1;
            if (indices) {
                const uint32_t t[6] = {p00, p10, p11, p00, p11, p01};
                for (uint32_t i = 0; i < 6; ++i) indices[ni + i] = t[i];
            }
            ni += 6;
        }
        break;
    }
    default:
        return AGES_ERR_INVALID_ARG;
    }
    *out_point_count = np;
    *out_index_count = ni;
    return AGES_OK;
}

}  // namespace phys
}  // namespace ages
