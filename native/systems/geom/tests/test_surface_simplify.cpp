// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// op_simplify: targets and quadrics on a 200k triangle noisy sphere, the
// max_error distance bound, kept UV seams, errors, and parallel == serial.
#include "surface_common.hpp"

#include <set>
#include <tuple>

using namespace surface_test;

// The sanitizers make 200k triangles take ten minutes, so they get a tenth.
#if defined(__SANITIZE_ADDRESS__)
#define SMALL_MESH 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define SMALL_MESH 1
#endif
#endif

namespace {

#ifdef SMALL_MESH
constexpr int kRings = 50, kDivisor = 10;  // 20 000 triangles
#else
constexpr int kRings = 158, kDivisor = 1;  // 199 712 triangles
#endif
constexpr int kTriangleTarget = 20000 / kDivisor, kVertexTarget = 5000 / kDivisor;

ages_geom_simplify_opts simplify_opts(ages_geom_mesh mesh, ages_geom_mesh out, int32_t target)
{
    auto o = options<ages_geom_simplify_opts>(AGES_GEOM_SIMPLIFY_OPTS_VERSION);
    o.mesh = mesh;
    o.out = out;
    o.target = target;
    return o;
}

struct Seams {
    int edges = 0;
    std::set<std::tuple<double, double, double>> points;
};

Seams seams(const FDynamicMesh3& mesh)
{
    Seams s;
    const auto* uvs = mesh.Attributes()->GetUVLayer(0);
    for (int e : mesh.EdgeIndicesItr()) {
        if (!uvs->IsSeamEdge(e)) continue;
        ++s.edges;
        const auto v = mesh.GetEdgeV(e);
        for (int vid : {v.A, v.B}) {
            const FVector3d p = mesh.GetVertex(vid);
            s.points.insert({p.X, p.Y, p.Z});
        }
    }
    return s;
}

}  // namespace

int main()
{
    const TriMesh noisy = sphere(kRings, 0.01);
    std::vector<uint8_t> serial;
    {
        Fixture f;
        const ages_geom_mesh in = f.create(noisy);
        const ages_geom_mesh out = f.create();
        const FDynamicMesh3& source = f.get(in);
        const std::vector<uint8_t> original = dump(source);
        CHECK(source.TriangleCount() == 8 * kRings * kRings);

        auto report = options<ages_geom_report>(AGES_GEOM_REPORT_VERSION);
        auto exec = options<ages_geom_exec>(AGES_GEOM_EXEC_VERSION);
        exec.report = &report;

        // Triangle target, every quadric.
        for (int quadric = AGES_GEOM_QUADRIC_ATTRIBUTE; quadric <= AGES_GEOM_QUADRIC_VOLUME; ++quadric) {
            auto o = simplify_opts(in, out, AGES_GEOM_SIMPLIFY_TRIANGLES);
            o.quadric = quadric;
            o.target_count = kTriangleTarget;
            CHECK(f.api->op_simplify(f.ctx, &o, &exec) == AGES_OK);
            const FDynamicMesh3& result = f.get(out);
            const double error = hausdorff(f.get(in), result);
            std::printf("quadric %d: %d triangles, hausdorff %.4f, reported %.4f, volume %.4f\n", quadric,
                        result.TriangleCount(), error, report.values[0], volume(result));
            CHECK(result.TriangleCount() <= kTriangleTarget && result.TriangleCount() > kTriangleTarget * 19 / 20);
            CHECK(report.counts[0] == result.TriangleCount() && report.counts[1] == result.VertexCount());
            CHECK(result.CheckValidity(FDynamicMesh3::FValidityOptions::Permissive()));
            CHECK(error < 0.02 && report.values[0] > 0 && report.values[0] <= error + 1e-9);
            CHECK(fabs(volume(result) - volume(f.get(in))) < 0.02 * volume(f.get(in)));
        }
        CHECK(dump(f.get(in)) == original);  // the input of a to-another-mesh call is untouched

        auto o = simplify_opts(in, out, AGES_GEOM_SIMPLIFY_VERTICES);
        o.target_count = kVertexTarget;
        CHECK(f.api->op_simplify(f.ctx, &o, &exec) == AGES_OK);
        CHECK(f.get(out).VertexCount() <= kVertexTarget && f.get(out).VertexCount() > kVertexTarget * 9 / 10);

        // A ratio is a triangle target the binding computes.
        o = simplify_opts(in, out, AGES_GEOM_SIMPLIFY_TRIANGLES);
        o.target_count = f.get(in).TriangleCount() / 10;
        CHECK(f.api->op_simplify(f.ctx, &o, &exec) == AGES_OK);
        CHECK(f.get(out).TriangleCount() <= f.get(in).TriangleCount() / 10);

        // Distance limit.
        for (double limit : {0.002, 0.01}) {
            o = simplify_opts(in, out, AGES_GEOM_SIMPLIFY_MAX_ERROR);
            o.max_error = limit;
            CHECK(f.api->op_simplify(f.ctx, &o, &exec) == AGES_OK);
            const double error = hausdorff(f.get(in), f.get(out));
            std::printf("max_error %.4f: %d triangles, hausdorff %.5f, reported %.5f\n", limit,
                        f.get(out).TriangleCount(), error, report.values[0]);
            CHECK(error <= 1.5 * limit);
            CHECK(f.get(out).TriangleCount() < f.get(in).TriangleCount() / 2);
        }

        o = simplify_opts(in, out, AGES_GEOM_SIMPLIFY_EDGE_LENGTH);
        o.min_edge_length = 0.05 * 158 / kRings;
        CHECK(f.api->op_simplify(f.ctx, &o, &exec) >= AGES_OK);
        CHECK(f.get(out).TriangleCount() < f.get(in).TriangleCount() / 5);

        // Planar: a flat-sided cube drops to its 12 triangles.
        const ages_geom_mesh box = f.create(cube());
        o = simplify_opts(box, ages_geom_mesh{}, AGES_GEOM_SIMPLIFY_PLANAR);
        CHECK(f.api->op_simplify(f.ctx, &o, &exec) == AGES_OK);
        CHECK(f.get(box).TriangleCount() == 12);

        // No attributes at all (temporary normals), in place.
        const ages_geom_mesh bare = f.create(sphere(20));
        f.get(bare).DiscardAttributes();
        o = simplify_opts(bare, ages_geom_mesh{}, AGES_GEOM_SIMPLIFY_TRIANGLES);
        o.target_count = 500;
        CHECK(f.api->op_simplify(f.ctx, &o, &exec) == AGES_OK);
        CHECK(f.get(bare).TriangleCount() <= 500 && !f.get(bare).HasVertexNormals() && !f.get(bare).HasAttributes());

        // Constrained UV seams stay exactly where they were.
        const Seams before = seams(f.get(in));
        CHECK(before.edges > 0);
        o = simplify_opts(in, out, AGES_GEOM_SIMPLIFY_TRIANGLES);
        o.target_count = kTriangleTarget;
        o.flags = AGES_GEOM_SIMPLIFY_NO_SEAM_COLLAPSE;
        CHECK(f.api->op_simplify(f.ctx, &o, &exec) >= AGES_OK);
        const Seams after = seams(f.get(out));
        std::printf("seams: %d -> %d edges, %d triangles\n", before.edges, after.edges, f.get(out).TriangleCount());
        CHECK(after.edges == before.edges);
        for (const auto& p : after.points) CHECK(before.points.count(p) == 1);

        // Fully constrained boundaries cannot reach an impossible target.
        const ages_geom_mesh open = f.create(mirrored_wave(30));
        o = simplify_opts(open, ages_geom_mesh{}, AGES_GEOM_SIMPLIFY_TRIANGLES);
        o.target_count = 1;
        o.mesh_boundary = AGES_GEOM_EDGE_FIXED;
        CHECK(f.api->op_simplify(f.ctx, &o, &exec) == AGES_GEOM_PARTIAL);
        CHECK(report.warnings == AGES_GEOM_WARN_TARGET_NOT_REACHED);

        // Rejected calls leave outputs alone.
        const std::vector<uint8_t> kept = dump(f.get(out));
        o = simplify_opts(in, out, 5);
        CHECK(f.api->op_simplify(f.ctx, &o, nullptr) == AGES_ERR_INVALID_ARG);
        o = simplify_opts(in, out, AGES_GEOM_SIMPLIFY_MAX_ERROR);
        o.max_error = NAN;
        CHECK(f.api->op_simplify(f.ctx, &o, nullptr) == AGES_ERR_INVALID_ARG);
        o = simplify_opts(in, out, 0);
        o.target_count = -1;
        CHECK(f.api->op_simplify(f.ctx, &o, nullptr) == AGES_ERR_INVALID_ARG);
        o = simplify_opts(in, ages_geom_mesh{12345}, 0);
        CHECK(f.api->op_simplify(f.ctx, &o, nullptr) == AGES_ERR_INVALID_HANDLE);
        int32_t cancel = 1;
        exec.cancel = &cancel;
        o = simplify_opts(in, out, 0);
        o.target_count = 100;
        CHECK(f.api->op_simplify(f.ctx, &o, &exec) == AGES_GEOM_ERR_CANCELLED);
        CHECK(dump(f.get(out)) == kept);
        exec.cancel = nullptr;

        // An empty mesh simplifies to an empty mesh.
        const ages_geom_mesh empty = f.create();
        o = simplify_opts(empty, ages_geom_mesh{}, AGES_GEOM_SIMPLIFY_TRIANGLES);
        CHECK(f.api->op_simplify(f.ctx, &o, nullptr) == AGES_OK);

        o = simplify_opts(in, out, AGES_GEOM_SIMPLIFY_TRIANGLES);
        o.target_count = kTriangleTarget;
        CHECK(f.api->op_simplify(f.ctx, &o, nullptr) == AGES_OK);
        serial = dump(f.get(out));
    }
    {
        Fixture f(4);
        const ages_geom_mesh in = f.create(noisy);
        const ages_geom_mesh out = f.create();
        auto o = simplify_opts(in, out, AGES_GEOM_SIMPLIFY_TRIANGLES);
        o.target_count = kTriangleTarget;
        auto exec = options<ages_geom_exec>(AGES_GEOM_EXEC_VERSION);
        exec.flags = AGES_GEOM_EXEC_PARALLEL;
        CHECK(f.api->op_simplify(f.ctx, &o, &exec) == AGES_OK);
        CHECK(dump(f.get(out)) == serial);
    }
    std::printf("AGES-PASS geom surface simplify\n");
    return 0;
}
