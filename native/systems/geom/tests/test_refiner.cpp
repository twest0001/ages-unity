// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The refiner family shared with the other tracks (Remesher, QueueRemesher,
// MeshConstraintsUtil): edge lengths on a sphere converge to the target.
#include "src/ops_internal.hpp"

#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "MeshConstraintsUtil.h"
#include "QueueRemesher.h"
#include "Remesher.h"
#include "Spatial/SpatialInterfaces.h"
#include "test_geom.hpp"

AGES_PLUGIN_ENTRY(geom);

using namespace ages::geom;

namespace {

class UnitSphere : public IProjectionTarget {
public:
    FVector3d Project(const FVector3d& p, int) override { return Normalized(p); }
};

// The fraction of edges within [0.66, 1.33] of the target.
double in_range(const FDynamicMesh3& mesh, double target)
{
    int good = 0;
    for (int e : mesh.EdgeIndicesItr()) {
        const auto v = mesh.GetEdgeV(e);
        const double l = (mesh.GetVertex(v.A) - mesh.GetVertex(v.B)).Length();
        good += l >= 0.66 * target && l <= 1.33 * target;
    }
    return static_cast<double>(good) / mesh.EdgeCount();
}

bool valid(const FDynamicMesh3& mesh)
{
    return mesh.CheckValidity(FDynamicMesh3::FValidityOptions(true, true), EValidityCheckFailMode::ReturnOnly);
}

void setup(FRemesher& r, IProjectionTarget& sphere, double target)
{
    // A mesh with attributes (here material ids) wants a constraint set.
    r.SetExternalConstraints(TOptional<FMeshConstraints>(FMeshConstraints()));
    r.SetTargetEdgeLength(target);
    r.SmoothSpeedT = 0.5;
    r.SmoothType = FRemesher::ESmoothTypes::Uniform;
    r.SetProjectionTarget(&sphere);
    r.ProjectionMode = FRemesher::ETargetProjectionMode::AfterRefinement;
}

void check_remeshed(Geom& g, ages_geom_mesh m, double target, const char* name)
{
    const FDynamicMesh3& mesh = find_mesh(g.ctx, m)->Mesh;
    const double fraction = in_range(mesh, target);
    const ages_geom_mesh_check report = g.inspect(m);
    std::printf("%s: %d triangles, %.1f%% of edges in range, volume %.4f\n", name, mesh.TriangleCount(),
                100 * fraction, report.volume);
    CHECK(valid(mesh));
    CHECK(fraction >= 0.9);
    CHECK(!(report.problems & (AGES_GEOM_PROBLEM_OPEN | AGES_GEOM_PROBLEM_INVALID)) && report.components == 1);
    CHECK(std::fabs(report.volume - 4.18879) < 0.1);
}

}  // namespace

int main()
{
    Geom g;
    UnitSphere sphere;
    const double target = 0.15;
    const ages_geom_mesh m = g.mesh();
    const uint32_t bare = AGES_GEOM_PRIM_NO_UVS | AGES_GEOM_PRIM_NO_NORMALS;

    // A UV sphere starts with long edges at the equator and tiny ones at the poles.
    CHECK(g.primitive(m, AGES_GEOM_PRIM_SPHERE, {1, 0, 0}, 10, 40, 0, bare) == AGES_OK);
    CHECK(in_range(find_mesh(g.ctx, m)->Mesh, target) < 0.5);
    {
        FRemesher r(&find_mesh(g.ctx, m)->Mesh);
        setup(r, sphere, target);
        for (int pass = 0; pass < 30; ++pass) r.BasicRemeshPass();
    }
    check_remeshed(g, m, target, "Remesher");

    CHECK(g.primitive(m, AGES_GEOM_PRIM_BOX_SPHERE, {1, 0, 0}, 3, 0, 0, bare) == AGES_OK);
    {
        FQueueRemesher r(&find_mesh(g.ctx, m)->Mesh);
        setup(r, sphere, target);
        r.BasicRemeshPass();
    }
    check_remeshed(g, m, target, "QueueRemesher");

    // With UV and normal seams constrained, the overlays stay consistent.
    CHECK(g.primitive(m, AGES_GEOM_PRIM_SPHERE, {1, 0, 0}, 10, 20) == AGES_OK);
    {
        FDynamicMesh3& mesh = find_mesh(g.ctx, m)->Mesh;
        FMeshConstraints constraints;
        FMeshConstraintsUtil::ConstrainAllBoundariesAndSeams(
            constraints, mesh, EEdgeRefineFlags::NoFlip, EEdgeRefineFlags::NoConstraint,
            EEdgeRefineFlags::NoConstraint, /*splits*/ true, /*smoothing*/ false, /*collapse*/ false,
            /*parallel*/ false);
        CHECK(constraints.HasConstraints());
        FQueueRemesher r(&mesh);
        setup(r, sphere, target);
        r.SetExternalConstraints(TOptional<FMeshConstraints>(MoveTemp(constraints)));
        r.BasicRemeshPass();
        CHECK(valid(mesh));
        int seams = 0;
        for (int e : mesh.EdgeIndicesItr()) seams += mesh.Attributes()->IsSeamEdge(e);
        CHECK(seams > 10);
    }
    CHECK(in_range(find_mesh(g.ctx, m)->Mesh, target) >= 0.7);
    CHECK(!(g.inspect(m).problems & (AGES_GEOM_PROBLEM_OPEN | AGES_GEOM_PROBLEM_INVALID)));

    g.close();
    CHECK(g.host.errors_logged.load() == 0);
    std::printf("AGES-PASS geom refiner\n");
    return 0;
}
