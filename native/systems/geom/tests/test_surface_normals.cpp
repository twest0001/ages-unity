// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// op_normals: analytic sphere, split angle on a cube, topology modes, errors, and
// identical results with a 4-thread host.
#include "surface_common.hpp"

using namespace surface_test;

namespace {

ages_geom_normals_opts normals_opts(ages_geom_mesh mesh, int32_t topology)
{
    auto o = options<ages_geom_normals_opts>(AGES_GEOM_NORMALS_OPTS_VERSION);
    o.mesh = mesh;
    o.topology = topology;
    return o;
}

double worst_sphere_error(const FDynamicMesh3& mesh, double sign)
{
    const auto* overlay = mesh.Attributes()->PrimaryNormals();
    double worst = 0;
    for (int e : overlay->ElementIndicesItr()) {
        const FVector3f n = overlay->GetElement(e);
        const FVector3d p = mesh.GetVertex(overlay->GetParentVertex(e));
        const Vec a = normalized({p.X, p.Y, p.Z});
        worst = fmax(worst, length({n.X - sign * a.x, n.Y - sign * a.y, n.Z - sign * a.z}));
    }
    return worst;
}

}  // namespace

int main()
{
    std::vector<uint8_t> serial;
    {
        Fixture f;
        const ages_geom_mesh ball = f.create(sphere(48), false, false);
        auto o = normals_opts(ball, AGES_GEOM_NORMALS_PER_VERTEX);
        CHECK(f.api->op_normals(f.ctx, &o, nullptr) == AGES_OK);
        const FDynamicMesh3& mesh = f.get(ball);
        CHECK(mesh.Attributes()->NumUVLayers() == 0);
        CHECK(mesh.Attributes()->PrimaryNormals()->ElementCount() == mesh.VertexCount());
        CHECK(worst_sphere_error(mesh, 1.0) < 1e-3);
        CHECK(mesh.CheckValidity());
        serial = dump(mesh);

        o.flags = AGES_GEOM_NORMALS_INVERT;
        o.topology = AGES_GEOM_NORMALS_KEEP_TOPOLOGY;
        CHECK(f.api->op_normals(f.ctx, &o, nullptr) == AGES_OK);
        CHECK(worst_sphere_error(f.get(ball), -1.0) < 1e-3);

        const ages_geom_mesh box = f.create(cube(), false, false);
        o = normals_opts(box, AGES_GEOM_NORMALS_SPLIT_ANGLE);
        CHECK(f.api->op_normals(f.ctx, &o, nullptr) == AGES_OK);
        CHECK(f.get(box).Attributes()->PrimaryNormals()->ElementCount() == 24);
        // KEEP_TOPOLOGY leaves the 24 elements alone.
        o.topology = AGES_GEOM_NORMALS_KEEP_TOPOLOGY;
        CHECK(f.api->op_normals(f.ctx, &o, nullptr) == AGES_OK);
        CHECK(f.get(box).Attributes()->PrimaryNormals()->ElementCount() == 24);
        // A split angle above the dihedral angle smooths the cube.
        o.topology = AGES_GEOM_NORMALS_SPLIT_ANGLE;
        o.split_angle_deg = 100.0f;
        CHECK(f.api->op_normals(f.ctx, &o, nullptr) == AGES_OK);
        CHECK(f.get(box).Attributes()->PrimaryNormals()->ElementCount() == 8);
        o.topology = AGES_GEOM_NORMALS_PER_TRIANGLE;
        CHECK(f.api->op_normals(f.ctx, &o, nullptr) == AGES_OK);
        CHECK(f.get(box).Attributes()->PrimaryNormals()->ElementCount() == 36);
        o.topology = AGES_GEOM_NORMALS_SPLIT_GROUPS;
        CHECK(f.api->op_normals(f.ctx, &o, nullptr) == AGES_OK);
        CHECK(f.get(box).Attributes()->PrimaryNormals()->ElementCount() == 8);

        // Rejected calls leave the mesh alone.
        const std::vector<uint8_t> before = dump(f.get(box));
        o.topology = 5;
        CHECK(f.api->op_normals(f.ctx, &o, nullptr) == AGES_ERR_INVALID_ARG);
        o = normals_opts(box, AGES_GEOM_NORMALS_PER_TRIANGLE);
        o.flags = 8;
        CHECK(f.api->op_normals(f.ctx, &o, nullptr) == AGES_ERR_INVALID_ARG);
        o.flags = 0;
        o.split_angle_deg = NAN;
        CHECK(f.api->op_normals(f.ctx, &o, nullptr) == AGES_ERR_INVALID_ARG);
        o.split_angle_deg = 0;
        o.version = 99;
        CHECK(f.api->op_normals(f.ctx, &o, nullptr) == AGES_ERR_VERSION);
        o = normals_opts(ages_geom_mesh{}, AGES_GEOM_NORMALS_PER_VERTEX);
        CHECK(f.api->op_normals(f.ctx, &o, nullptr) == AGES_ERR_INVALID_HANDLE);
        CHECK(f.api->op_normals(f.ctx, nullptr, nullptr) == AGES_ERR_INVALID_ARG);
        int32_t cancel = 1;
        auto exec = options<ages_geom_exec>(AGES_GEOM_EXEC_VERSION);
        exec.cancel = &cancel;
        o = normals_opts(box, AGES_GEOM_NORMALS_PER_TRIANGLE);
        CHECK(f.api->op_normals(f.ctx, &o, &exec) == AGES_GEOM_ERR_CANCELLED);
        CHECK(dump(f.get(box)) == before);

        // Empty meshes are valid input.
        const ages_geom_mesh empty = f.create();
        o = normals_opts(empty, AGES_GEOM_NORMALS_SPLIT_ANGLE);
        CHECK(f.api->op_normals(f.ctx, &o, nullptr) == AGES_OK);
    }
    {
        Fixture f(4);
        const ages_geom_mesh ball = f.create(sphere(48), false, false);
        const auto o = normals_opts(ball, AGES_GEOM_NORMALS_PER_VERTEX);
        auto exec = options<ages_geom_exec>(AGES_GEOM_EXEC_VERSION);
        exec.flags = AGES_GEOM_EXEC_PARALLEL;
        CHECK(f.api->op_normals(f.ctx, &o, &exec) == AGES_OK);
        CHECK(dump(f.get(ball)) == serial);
    }
    std::printf("AGES-PASS geom surface normals\n");
    return 0;
}
