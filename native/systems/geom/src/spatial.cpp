// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Spatial indices and queries (DESIGN 4.4). query_range allocates nothing.
#include "ops_internal.hpp"
#include "views.hpp"

#include "MeshQueries.h"
#include "Spatial/FastWinding.h"
#include "Spatial/MeshAABBTree3.h"

namespace ages {
namespace geom {

typedef TMeshAABBTree3<FDynamicMesh3> FMeshTree;
typedef TFastWindingTree<FDynamicMesh3> FWindingTree;

struct SpatialObject {
    ages_geom_mesh Mesh{};
    uint32_t Flags = 0;
    uint64_t BuiltStamp = 0;  // mesh stamp the trees were built from; 0 = never
    TUniquePtr<FMeshTree> Tree;
    TUniquePtr<FWindingTree> Winding;
};

SpatialObject* create_spatial_object(const ages::Host& host, ages_geom_mesh mesh, uint32_t flags)
{
    SpatialObject* spatial = host.create<SpatialObject>();
    if (spatial) {
        spatial->Mesh = mesh;
        spatial->Flags = flags;
    }
    return spatial;
}
void destroy_spatial_object(const ages::Host& host, SpatialObject* spatial) { host.destroy(spatial); }
ages_geom_mesh spatial_object_mesh(const SpatialObject* spatial) { return spatial->Mesh; }
uint32_t spatial_object_flags(const SpatialObject* spatial) { return spatial->Flags; }
bool spatial_object_built(const SpatialObject* spatial) { return spatial->BuiltStamp != 0; }

uint64_t spatial_object_built_stamp(const SpatialObject* spatial) { return spatial->BuiltStamp; }
void set_spatial_built_stamp(SpatialObject& spatial, uint64_t stamp) { spatial.BuiltStamp = stamp; }

void build_spatial(SpatialObject& spatial, const MeshObject& mesh)
{
    spatial.Winding.Reset();
    spatial.Tree.Reset();
    if (mesh.Mesh.TriangleCount() > 0) {
        spatial.Tree = MakeUnique<FMeshTree>(&mesh.Mesh);
        if (spatial.Flags & AGES_GEOM_SPATIAL_WINDING) spatial.Winding = MakeUnique<FWindingTree>(spatial.Tree.Get());
    }
    spatial.BuiltStamp = mesh.Stamp;
}

namespace {

// Below this the two planes count as parallel.
constexpr double kParallelSinSquared = 1e-12;

// Whether two triangles with parallel planes cover a common area. The ported
// pair test takes rounding noise between two such normals for a direction and
// then reports triangles that are far apart within their plane.
bool coplanar_overlap(const FTriangle3d& a, const FTriangle3d& b, const FVector3d& normal)
{
    const double size = FMath::Max((a.V[1] - a.V[0]).Length(), (b.V[1] - b.V[0]).Length());
    const double tolerance = 1e-7 * size;
    for (const FVector3d& p : b.V) {
        if (FMath::Abs(normal.Dot(p - a.V[0])) > tolerance) return false;
    }
    // Separating axes: the in-plane normal of each edge. Touching is apart.
    for (const FTriangle3d* t : {&a, &b}) {
        for (int32 j = 0; j < 3; ++j) {
            FVector3d axis = normal.Cross(t->V[(j + 1) % 3] - t->V[j]);
            if (!axis.Normalize(0.0)) continue;
            double min_a = TNumericLimits<double>::Max(), max_a = -min_a, min_b = min_a, max_b = -min_a;
            for (int32 k = 0; k < 3; ++k) {
                const double da = axis.Dot(a.V[k]), db = axis.Dot(b.V[k]);
                min_a = FMath::Min(min_a, da);
                max_a = FMath::Max(max_a, da);
                min_b = FMath::Min(min_b, db);
                max_b = FMath::Max(max_b, db);
            }
            if (max_a <= min_b + tolerance || max_b <= min_a + tolerance) return false;
        }
    }
    return true;
}

}  // namespace

bool has_self_intersections(const FDynamicMesh3& mesh)
{
    if (mesh.TriangleCount() == 0) return false;
    const FMeshTree tree(&mesh);
    bool found = false;
    // Returning false keeps the tree from collecting intersection geometry.
    tree.FindAllSelfIntersections(true, FMeshTree::FQueryOptions(), [&found](FIntrTriangle3Triangle3d& pair) {
        if (found) return false;
        const FTriangle3d a = pair.GetTriangle0(), b = pair.GetTriangle1();
        const FVector3d na = VectorUtil::Normal(a.V[0], a.V[1], a.V[2]);
        const FVector3d nb = VectorUtil::Normal(b.V[0], b.V[1], b.V[2]);
        if (na.Cross(nb).SquaredLength() < kParallelSinSquared) {
            found = coplanar_overlap(a, b, na);
        } else {
            found = FIntrTriangle3Triangle3d::Intersects(a, b);
        }
        return false;
    });
    return found;
}

namespace {

// Everything one batch needs, resolved once.
struct QueryContext {
    const FDynamicMesh3* Mesh;
    const SpatialObject* Spatial;
    bool SwapFacing;
    // Placement: p_outer = Scale * Rotation(p_mesh) + Translation (Scale uniform).
    bool Placed = false;
    FQuaterniond Rotation = FQuaterniond::Identity();
    FVector3d Translation = FVector3d(0, 0, 0);
    double Scale = 1;

    FVector3d point_to_mesh(const FVector3d& p) const
    {
        return Placed ? Rotation.InverseMultiply(p - Translation) / Scale : p;
    }
    FVector3d point_to_outer(const FVector3d& p) const
    {
        return Placed ? Rotation * (p * Scale) + Translation : p;
    }
    FVector3d direction_to_mesh(const FVector3d& d) const
    {
        return Placed ? Rotation.InverseMultiply(d) * (Scale < 0 ? -1.0 : 1.0) : d;
    }
    FVector3d normal_to_outer(const FVector3d& n) const
    {
        return Placed ? (Rotation * n) * (Scale < 0 ? -1.0 : 1.0) : n;
    }
};

FVector3d to_double(const ages_vec3& v) { return FVector3d(v.x, v.y, v.z); }
ages_vec3 to_float(const FVector3d& v) { return ages_vec3{(float)v.X, (float)v.Y, (float)v.Z}; }
bool is_finite(const FVector3d& v) { return FMath::IsFinite(v.X) && FMath::IsFinite(v.Y) && FMath::IsFinite(v.Z); }

// Barycentric weights of the host's second and third corner.
void host_barycentrics(const QueryContext& q, const FVector3d& mesh_bary, float* b, float* c)
{
    *b = (float)(q.SwapFacing ? mesh_bary.Z : mesh_bary.Y);
    *c = (float)(q.SwapFacing ? mesh_bary.Y : mesh_bary.Z);
}

void query_ray(const QueryContext& q, const ages_geom_ray& in, ages_geom_ray_hit& out)
{
    out = ages_geom_ray_hit{};
    out.triangle = -1;
    const FVector3d origin = q.point_to_mesh(to_double(in.origin));
    FVector3d direction = q.direction_to_mesh(to_double(in.direction));
    const double length = direction.Length();
    if (!q.Spatial->Tree || !is_finite(origin) || !(length > 0) || !FMath::IsFinite(length)) return;
    direction /= length;

    IMeshSpatial::FQueryOptions options;
    const double scale = FMath::Abs(q.Scale);
    if (in.max_distance > 0) options.MaxDistance = (double)in.max_distance / scale;
    double t = 0;
    int tid = IndexConstants::InvalidID;
    FVector3d bary;
    if (!q.Spatial->Tree->FindNearestHitTriangle(FRay3d(origin, direction, true), t, tid, bary, options)) return;
    out.triangle = tid;
    out.distance = (float)(t * scale);
    host_barycentrics(q, bary, &out.bary_b, &out.bary_c);
    out.normal = to_float(q.normal_to_outer(q.Mesh->GetTriNormal(tid)));
}

void query_closest(const QueryContext& q, const ages_geom_point_query& in, ages_geom_closest& out)
{
    out = ages_geom_closest{};
    out.triangle = -1;
    const FVector3d point = q.point_to_mesh(to_double(in.point));
    if (!q.Spatial->Tree || !is_finite(point)) return;

    IMeshSpatial::FQueryOptions options;
    const double scale = FMath::Abs(q.Scale);
    if (in.max_distance > 0) options.MaxDistance = (double)in.max_distance / scale;
    double distance_sqr = 0;
    const int tid = q.Spatial->Tree->FindNearestTriangle(point, distance_sqr, options);
    if (tid < 0) return;
    const FDistPoint3Triangle3d nearest = TMeshQueries<FDynamicMesh3>::TriangleDistance(*q.Mesh, tid, point);
    out.triangle = tid;
    out.distance = (float)(FMath::Sqrt(distance_sqr) * scale);
    host_barycentrics(q, nearest.TriangleBaryCoords, &out.bary_b, &out.bary_c);
    out.point = to_float(q.point_to_outer(nearest.ClosestTrianglePoint));
}

void query_winding(const QueryContext& q, const ages_vec3& in, float& out)
{
    const FVector3d point = q.point_to_mesh(to_double(in));
    out = q.Spatial->Winding && is_finite(point) ? (float)q.Spatial->Winding->FastWindingNumber(point) : 0.0f;
}

template <class In, class Out, class Fn>
ages_result run_range(const ages_geom_query_batch& batch, uint32_t begin, uint32_t end, const Fn& fn)
{
    if (!view_holds(batch.input, end, sizeof(In)) || !view_holds(batch.output, end, sizeof(Out)))
        return AGES_ERR_INVALID_ARG;
    for (uint32_t i = begin; i < end; ++i) {
        In in;
        view_read(batch.input, i, &in, sizeof(in));
        Out out;
        fn(in, out);
        view_write(batch.output, i, &out, sizeof(out));
    }
    return AGES_OK;
}

}  // namespace

namespace api {

ages_result AGES_CALL spatial_build(ages_plugin_ctx* ctx, ages_geom_spatial spatial, const ages_geom_exec* c_exec)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    Exec exec(c_exec);
    if (exec.status() != AGES_OK) return exec.status();
    SpatialObject* object = find_spatial(ctx, spatial);
    if (!object) return AGES_ERR_INVALID_HANDLE;
    const MeshObject* mesh = find_mesh(ctx, object->Mesh);
    if (!mesh) return AGES_ERR_INTERNAL;
    if (exec.cancelled()) return AGES_GEOM_ERR_CANCELLED;
    build_spatial(*object, *mesh);
    return exec.success();
}

ages_result AGES_CALL query_range(ages_plugin_ctx* ctx, const ages_geom_query_batch* batch, uint32_t begin,
                                  uint32_t end, uint32_t /* worker_index */)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const ages_result r = check_struct(batch, AGES_GEOM_QUERY_BATCH_VERSION);
    if (r != AGES_OK) return r;
    if (begin > end || batch->flags != 0) return AGES_ERR_INVALID_ARG;
    const SpatialObject* spatial = find_spatial(ctx, batch->spatial);
    if (!spatial) return AGES_ERR_INVALID_HANDLE;
    const MeshObject* mesh = find_mesh(ctx, spatial->Mesh);
    if (!mesh) return AGES_ERR_INTERNAL;
    if (spatial->BuiltStamp != mesh->Stamp) return AGES_ERR_STATE;  // never built, or stale

    QueryContext q{&mesh->Mesh, spatial, ctx->config.facing == AGES_GEOM_FACING_AB_AC};
    if (batch->world_from_mesh) {
        const ages_transform& t = *batch->world_from_mesh;
        FTransformSRT3d transform;
        if (!to_transform(t, transform) || t.scale.x != t.scale.y || t.scale.x != t.scale.z || t.scale.x == 0)
            return AGES_ERR_INVALID_ARG;
        q.Placed = true;
        q.Rotation = transform.GetRotation();
        q.Translation = transform.GetTranslation();
        q.Scale = t.scale.x;
    }

    switch (batch->kind) {
    case AGES_GEOM_QUERY_RAY_NEAREST:
    case AGES_GEOM_QUERY_RAY_ANY:  // the nearest hit also answers "any"
        return run_range<ages_geom_ray, ages_geom_ray_hit>(
            *batch, begin, end, [&q](const ages_geom_ray& in, ages_geom_ray_hit& out) { query_ray(q, in, out); });
    case AGES_GEOM_QUERY_CLOSEST_POINT:
        return run_range<ages_geom_point_query, ages_geom_closest>(
            *batch, begin, end,
            [&q](const ages_geom_point_query& in, ages_geom_closest& out) { query_closest(q, in, out); });
    case AGES_GEOM_QUERY_WINDING:
        if (!(spatial->Flags & AGES_GEOM_SPATIAL_WINDING)) return AGES_ERR_STATE;
        return run_range<ages_vec3, float>(*batch, begin, end,
                                           [&q](const ages_vec3& in, float& out) { query_winding(q, in, out); });
    default:
        return AGES_ERR_INVALID_ARG;
    }
}

}  // namespace api
}  // namespace geom
}  // namespace ages
