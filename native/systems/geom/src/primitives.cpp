// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// mesh_set_primitive: runs one of the ported mesh generators, then places its
// output on the host's axes. The generators build in X-forward, Y-right, Z-up.
#include "ops_internal.hpp"

#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Generators/BoxSphereGenerator.h"
#include "Generators/CapsuleGenerator.h"
#include "Generators/DiscMeshGenerator.h"
#include "Generators/GridBoxMeshGenerator.h"
#include "Generators/RectangleMeshGenerator.h"
#include "Generators/SphereGenerator.h"
#include "Generators/SweepGenerator.h"

namespace ages {
namespace geom {

namespace {

// Per-axis step limit; keeps the generators' int arithmetic far from overflow.
constexpr uint32_t kMaxSteps = 1u << 20;

int32 step_or(uint32_t step, int32 fallback)
{
    return step ? static_cast<int32>(step) : fallback;
}

bool positive(float v)
{
    return FMath::IsFinite(v) && v > 0.0f;
}

bool fits(int64 triangles)
{
    return triangles <= static_cast<int64>(AGES_GEOM_MAX_TRIANGLES);
}

// Moves the generator's output from the generator frame to the host frame.
// `lift` is subtracted from generator Z first, to centre shapes that grow up
// from the origin.
void place(FMeshShapeGenerator& gen, const ages_space& space, double lift)
{
    const FVector3d forward(space.forward.x, space.forward.y, space.forward.z);
    const FVector3d right(space.right.x, space.right.y, space.right.z);
    const FVector3d up(space.up.x, space.up.y, space.up.z);
    for (FVector3d& v : gen.Vertices) {
        v = forward * v.X + right * v.Y + up * (v.Z - lift);
    }
    for (FVector3f& n : gen.Normals) {
        const FVector3d m = forward * static_cast<double>(n.X) + right * static_cast<double>(n.Y) +
                            up * static_cast<double>(n.Z);
        n = FVector3f(static_cast<float>(m.X), static_cast<float>(m.Y), static_cast<float>(m.Z));
    }
    // A mirroring basis turns the surface inside out unless the winding flips.
    if (forward.Dot(right.Cross(up)) < 0.0) {
        for (FIndex3i& t : gen.Triangles) Swap(t.B, t.C);
        for (FIndex3i& t : gen.TriangleUVs) Swap(t.B, t.C);
        for (FIndex3i& t : gen.TriangleNormals) Swap(t.B, t.C);
    }
}

// Generates, places and converts one shape into `mesh`.
bool emit(FDynamicMesh3& mesh, FMeshShapeGenerator& gen, const ages_plugin_ctx& ctx,
          const ages_geom_primitive_desc& desc, double lift)
{
    gen.Generate();
    place(gen, ctx.host.space(), lift);
    if (ctx.config.uv_origin == AGES_GEOM_UV_ORIGIN_BOTTOM_LEFT) {
        for (FVector2f& uv : gen.UVs) uv.Y = 1.0f - uv.Y;
    }
    if (!mesh.Copy(&gen) || !mesh.HasAttributes()) return false;

    if (desc.flags & AGES_GEOM_PRIM_NO_UVS) mesh.Attributes()->SetNumUVLayers(0);
    if (desc.flags & AGES_GEOM_PRIM_NO_NORMALS) mesh.Attributes()->SetNumNormalLayers(0);
    mesh.Attributes()->EnableMaterialID();
    FDynamicMeshMaterialAttribute* materials = mesh.Attributes()->GetMaterialID();
    const bool one_group = !(desc.flags & AGES_GEOM_PRIM_FACE_GROUPS);
    for (int32 t : mesh.TriangleIndicesItr()) {
        materials->SetValue(t, desc.material_id);
        if (one_group) mesh.SetTriangleGroup(t, 0);
    }
    return true;
}

}  // namespace

namespace api {

ages_result AGES_CALL mesh_set_primitive(ages_plugin_ctx* ctx, ages_geom_mesh mesh,
                                         const ages_geom_primitive_desc* desc)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result header = check_struct(desc, AGES_GEOM_PRIMITIVE_DESC_VERSION);
    if (header != AGES_OK) return header;
    MeshObject* out = find_mesh(ctx, mesh);
    if (!out) return AGES_ERR_INVALID_HANDLE;

    const uint32_t known = AGES_GEOM_PRIM_NO_UVS | AGES_GEOM_PRIM_NO_NORMALS | AGES_GEOM_PRIM_FACE_GROUPS;
    if (desc->flags & ~known) return AGES_ERR_INVALID_ARG;
    for (uint32_t s : desc->steps) {
        if (s > kMaxSteps) return AGES_GEOM_ERR_TOO_LARGE;
    }

    // Sizes along right, up, forward; for the round shapes x is the radius.
    const ages_vec3 e = desc->extents;
    const uint32_t* steps = desc->steps;
    MeshEdit edit(ctx, *out);
    bool ok = false;

    switch (desc->kind) {
    case AGES_GEOM_PRIM_BOX: {
        if (!positive(e.x) || !positive(e.y) || !positive(e.z)) return AGES_ERR_INVALID_ARG;
        const int64 r = step_or(steps[0], 1), u = step_or(steps[1], 1), f = step_or(steps[2], 1);
        if (!fits(4 * (r * u + u * f + f * r))) return AGES_GEOM_ERR_TOO_LARGE;
        FGridBoxMeshGenerator gen;
        gen.Box = FOrientedBox3d(FVector3d::Zero(), FVector3d(e.z * 0.5, e.x * 0.5, e.y * 0.5));
        gen.EdgeVertices = FIndex3i(static_cast<int32>(f) + 1, static_cast<int32>(r) + 1, static_cast<int32>(u) + 1);
        gen.bScaleUVByAspectRatio = false;
        gen.bPolygroupPerQuad = false;
        ok = emit(edit.mesh(), gen, *ctx, *desc, 0.0);
        break;
    }
    case AGES_GEOM_PRIM_SPHERE: {
        if (!positive(e.x)) return AGES_ERR_INVALID_ARG;
        const int32 lat = FMath::Max(step_or(steps[0], 16), 2);
        const int32 lon = FMath::Max(step_or(steps[1], 32), 3);
        if (!fits(2 * static_cast<int64>(lat) * lon)) return AGES_GEOM_ERR_TOO_LARGE;
        FSphereGenerator gen;
        gen.Radius = e.x;
        gen.NumPhi = lat + 1;
        gen.NumTheta = lon;
        ok = emit(edit.mesh(), gen, *ctx, *desc, 0.0);
        break;
    }
    case AGES_GEOM_PRIM_CAPSULE: {
        if (!positive(e.x) || !positive(e.y)) return AGES_ERR_INVALID_ARG;
        const int32 cap = FMath::Max(step_or(steps[0], 8), 2);
        const int32 circle = FMath::Max(step_or(steps[1], 32), 3);
        const int32 length = step_or(steps[2], 1);
        if (!fits(2 * (2 * static_cast<int64>(cap) + length) * circle)) return AGES_GEOM_ERR_TOO_LARGE;
        FCapsuleGenerator gen;
        gen.Radius = e.x;
        gen.SegmentLength = e.y;
        gen.NumHemisphereArcSteps = cap;
        gen.NumCircleSteps = circle;
        gen.NumSegmentSteps = length - 1;
        ok = emit(edit.mesh(), gen, *ctx, *desc, e.y * 0.5);
        break;
    }
    case AGES_GEOM_PRIM_CYLINDER: {
        if (!positive(e.x) || !positive(e.y)) return AGES_ERR_INVALID_ARG;
        const int32 circle = FMath::Max(step_or(steps[0], 32), 3);
        const int32 height = step_or(steps[1], 1);
        if (!fits(2 * static_cast<int64>(circle) * (static_cast<int64>(height) + 1))) return AGES_GEOM_ERR_TOO_LARGE;
        FCylinderGenerator gen;
        gen.Radius[0] = gen.Radius[1] = e.x;
        gen.Height = e.y;
        gen.AngleSamples = circle;
        gen.LengthSamples = height - 1;
        gen.bCapped = true;
        ok = emit(edit.mesh(), gen, *ctx, *desc, e.y * 0.5);
        break;
    }
    case AGES_GEOM_PRIM_PLANE: {
        if (!positive(e.x) || !positive(e.z)) return AGES_ERR_INVALID_ARG;
        const int32 r = step_or(steps[0], 1), f = step_or(steps[1], 1);
        if (!fits(2 * static_cast<int64>(r) * f)) return AGES_GEOM_ERR_TOO_LARGE;
        FRectangleMeshGenerator gen;
        gen.Width = e.z;
        gen.Height = e.x;
        gen.WidthVertexCount = f + 1;
        gen.HeightVertexCount = r + 1;
        gen.bScaleUVByAspectRatio = false;
        gen.bSinglePolyGroup = true;
        ok = emit(edit.mesh(), gen, *ctx, *desc, 0.0);
        break;
    }
    case AGES_GEOM_PRIM_DISC: {
        if (!positive(e.x)) return AGES_ERR_INVALID_ARG;
        const int32 angular = FMath::Max(step_or(steps[0], 32), 3);
        const int32 radial = step_or(steps[1], 1);
        if (!fits(static_cast<int64>(angular) * (2 * static_cast<int64>(radial) - 1))) return AGES_GEOM_ERR_TOO_LARGE;
        FDiscMeshGenerator gen;
        gen.Radius = e.x;
        gen.AngleSamples = angular;
        gen.RadialSamples = radial;
        gen.bSinglePolygroup = true;
        ok = emit(edit.mesh(), gen, *ctx, *desc, 0.0);
        break;
    }
    case AGES_GEOM_PRIM_BOX_SPHERE: {
        if (!positive(e.x)) return AGES_ERR_INVALID_ARG;
        const int32 n = step_or(steps[0], 8);
        if (n > (1 << 14) || !fits(12 * static_cast<int64>(n) * n)) return AGES_GEOM_ERR_TOO_LARGE;
        FBoxSphereGenerator gen;
        gen.Box = FOrientedBox3d(FVector3d::Zero(), FVector3d(1.0, 1.0, 1.0));
        gen.EdgeVertices = FIndex3i(n + 1, n + 1, n + 1);
        gen.bPolygroupPerQuad = false;
        gen.Radius = e.x;
        ok = emit(edit.mesh(), gen, *ctx, *desc, 0.0);
        break;
    }
    default:
        return AGES_ERR_INVALID_ARG;
    }

    if (!ok) return AGES_GEOM_ERR_FAILED;
    edit.commit();
    return AGES_OK;
}

}  // namespace api

}  // namespace geom
}  // namespace ages
