// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// op_remesh: edge lengths and surface distance, queue mode, constraints, errors,
// and parallel == serial.
#include "surface_common.hpp"

using namespace surface_test;

namespace {

ages_geom_remesh_opts remesh_opts(ages_geom_mesh mesh, ages_geom_mesh out)
{
    auto o = options<ages_geom_remesh_opts>(AGES_GEOM_REMESH_OPTS_VERSION);
    o.mesh = mesh;
    o.out = out;
    return o;
}

double fraction_in_range(const FDynamicMesh3& mesh, double target)
{
    int in = 0;
    for (int e : mesh.EdgeIndicesItr()) {
        const auto v = mesh.GetEdgeV(e);
        const FVector3d d = mesh.GetVertex(v.A) - mesh.GetVertex(v.B);
        const double length = sqrt(d.X * d.X + d.Y * d.Y + d.Z * d.Z);
        if (length >= 0.66 * target && length <= 1.33 * target) ++in;
    }
    return mesh.EdgeCount() ? (double)in / mesh.EdgeCount() : 0.0;
}

}  // namespace

int main()
{
    const TriMesh noisy = sphere(40, 0.03);
    const double target = 0.06;
    const double diagonal = 2.0 * sqrt(3.0);
    std::vector<uint8_t> serial[2];
    {
        Fixture f;
        const ages_geom_mesh in = f.create(noisy);
        const ages_geom_mesh out = f.create();
        for (int queue = 0; queue < 2; ++queue) {
            auto o = remesh_opts(in, out);
            o.target_edge_length = target;
            o.flags = queue ? AGES_GEOM_REMESH_QUEUE : 0;
            auto report = options<ages_geom_report>(AGES_GEOM_REPORT_VERSION);
            auto exec = options<ages_geom_exec>(AGES_GEOM_EXEC_VERSION);
            exec.report = &report;
            CHECK(f.api->op_remesh(f.ctx, &o, &exec) == AGES_OK);
            const FDynamicMesh3& result = f.get(out);
            const double fraction = fraction_in_range(result, target);
            const double error = hausdorff(f.get(in), result);
            std::printf("queue %d: %d triangles, %.1f%% edges in range, hausdorff %.4f\n", queue,
                        result.TriangleCount(), 100 * fraction, error);
            CHECK(fraction >= 0.9);
            CHECK(error < 0.01 * diagonal);
            CHECK(result.CheckValidity(FDynamicMesh3::FValidityOptions::Permissive()));
            CHECK(report.counts[0] == result.TriangleCount() && report.counts[1] == 20);
            serial[queue] = dump(result);
        }

        // Default target: the mean edge length of the input.
        auto o = remesh_opts(in, out);
        CHECK(f.api->op_remesh(f.ctx, &o, nullptr) == AGES_OK);
        const double ratio = (double)f.get(out).TriangleCount() / f.get(in).TriangleCount();
        CHECK(ratio > 0.6 && ratio < 1.7);

        // Every pass disabled and no reprojection: nothing moves.
        o.flags = AGES_GEOM_REMESH_NO_FLIPS | AGES_GEOM_REMESH_NO_SPLITS | AGES_GEOM_REMESH_NO_COLLAPSES |
                  AGES_GEOM_REMESH_NO_SMOOTHING | AGES_GEOM_REMESH_NO_REPROJECT;
        CHECK(f.api->op_remesh(f.ctx, &o, nullptr) == AGES_OK);
        CHECK(dump(f.get(out)) == dump(f.get(in)));

        // Errors leave the output alone.
        const std::vector<uint8_t> kept = dump(f.get(out));
        o = remesh_opts(in, out);
        o.target_edge_length = -1;
        CHECK(f.api->op_remesh(f.ctx, &o, nullptr) == AGES_ERR_INVALID_ARG);
        o = remesh_opts(in, out);
        o.smooth_speed = 2;
        CHECK(f.api->op_remesh(f.ctx, &o, nullptr) == AGES_ERR_INVALID_ARG);
        o = remesh_opts(in, out);
        o.smooth_type = 3;
        CHECK(f.api->op_remesh(f.ctx, &o, nullptr) == AGES_ERR_INVALID_ARG);
        o = remesh_opts(in, out);
        o.target_edge_length = 1e-7;
        CHECK(f.api->op_remesh(f.ctx, &o, nullptr) == AGES_GEOM_ERR_TOO_LARGE);
        int32_t cancel = 1;
        auto exec = options<ages_geom_exec>(AGES_GEOM_EXEC_VERSION);
        exec.cancel = &cancel;
        o = remesh_opts(in, out);
        CHECK(f.api->op_remesh(f.ctx, &o, &exec) == AGES_GEOM_ERR_CANCELLED);
        CHECK(dump(f.get(out)) == kept);

        const ages_geom_mesh empty = f.create();
        o = remesh_opts(empty, ages_geom_mesh{});
        CHECK(f.api->op_remesh(f.ctx, &o, nullptr) == AGES_OK);
    }
    for (int queue = 0; queue < 2; ++queue) {
        Fixture f(4);
        const ages_geom_mesh in = f.create(noisy);
        const ages_geom_mesh out = f.create();
        auto o = remesh_opts(in, out);
        o.target_edge_length = target;
        o.flags = queue ? AGES_GEOM_REMESH_QUEUE : 0;
        auto exec = options<ages_geom_exec>(AGES_GEOM_EXEC_VERSION);
        exec.flags = AGES_GEOM_EXEC_PARALLEL;
        CHECK(f.api->op_remesh(f.ctx, &o, &exec) == AGES_OK);
        CHECK(dump(f.get(out)) == serial[queue]);
    }
    std::printf("AGES-PASS geom surface remesh\n");
    return 0;
}
