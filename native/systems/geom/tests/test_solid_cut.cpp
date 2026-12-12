// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Plane cut: both sides closed and their volumes sum to the input.
#include "test_solid_util.hpp"

using namespace solidtest;

namespace {

ages_vec3 to_vec3(const FVector3d& v)
{
    return ages_vec3{(float)v.X, (float)v.Y, (float)v.Z};
}

ages_geom_plane_cut_opts cut_opts(ages_geom_mesh mesh, ages_geom_mesh other, const FVector3d& point,
                                  const FVector3d& normal, int cap)
{
    ages_geom_plane_cut_opts opts{};
    opts.size = sizeof(opts);
    opts.version = AGES_GEOM_PLANE_CUT_OPTS_VERSION;
    opts.mesh = mesh;
    opts.other = other;
    opts.plane_point = to_vec3(point);
    opts.plane_normal = to_vec3(normal);
    opts.cap = cap;
    opts.cap_material_id = -1;
    opts.cap_group = -1;
    return opts;
}

// Cuts a copy of `source` and checks both halves.
void check_cut(Fixture& f, ages_geom_mesh source, const FVector3d& point, const FVector3d& normal, int cap)
{
    const ages_geom_mesh mesh = f.create();
    const ages_geom_mesh other = f.create();
    f.mesh(mesh) = f.mesh(source);
    const double input = volume(f.mesh(source));

    const ages_geom_plane_cut_opts opts = cut_opts(mesh, other, point, normal, cap);
    const ages_result result = f.api->op_plane_cut(f.ctx, &opts, &f.exec);
    CHECK(result == AGES_OK);
    CHECK(f.report.counts[1] == 0);
    CHECK(valid(f.mesh(mesh)) && valid(f.mesh(other)));
    CHECK(boundary_edges(f.mesh(mesh)) == 0);
    CHECK(boundary_edges(f.mesh(other)) == 0);
    const double a = volume(f.mesh(mesh));
    const double b = volume(f.mesh(other));
    if (!near(a + b, input, 1e-6)) {
        std::fprintf(stderr, "cap %d: %.12g + %.12g != %.12g\n", cap, a, b, input);
        CHECK(false);
    }
    // The kept side is the one the normal points to.
    for (int vid : f.mesh(mesh).VertexIndicesItr()) {
        CHECK((f.mesh(mesh).GetVertex(vid) - point).Dot(normal) >= -1e-4);
    }
    CHECK(f.api->mesh_destroy(f.ctx, mesh) == AGES_OK && f.api->mesh_destroy(f.ctx, other) == AGES_OK);
}

void test_cuts()
{
    Fixture f;
    const ages_geom_mesh box = f.box(FVector3d(0, 0, 0), FVector3d(1, 1.5, 0.5), 4);
    const ages_geom_mesh sphere = f.sphere(FVector3d(0.1, 0.2, 0.3), 1.0, 20);
    CHECK(volume(f.mesh(box)) > 0 && volume(f.mesh(sphere)) > 0);

    Random random(1);
    const int caps[] = {AGES_GEOM_CAP_CDT, AGES_GEOM_CAP_MINIMAL, AGES_GEOM_CAP_SIMPLE};
    int cuts = 0;
    for (int i = 0; i < 40; ++i) {
        FVector3d normal(random.uniform(-1, 1), random.uniform(-1, 1), random.uniform(-1, 1));
        if (!normal.Normalize()) continue;
        const FVector3d point(random.uniform(-0.3, 0.3), random.uniform(-0.3, 0.3), random.uniform(-0.3, 0.3));
        for (int cap : caps) {
            check_cut(f, box, point, normal, cap);
            check_cut(f, sphere, point, normal, cap);
            cuts += 2;
        }
    }
    // Planes through grid vertices and edges of the box.
    for (int cap : caps) {
        check_cut(f, box, FVector3d(0, 0, 0), FVector3d(1, 0, 0), cap);
        check_cut(f, box, FVector3d(1.0 / 3.0, 0, 0), FVector3d(1, 0, 0), cap);
        check_cut(f, box, FVector3d(0, 0, 0), FVector3d(1, 1, 0).GetSafeNormal(), cap);
        cuts += 3;
    }
    std::printf("AGES-PASS geom plane cut: %d cuts, two closed halves, volume sum within 1e-6\n", cuts);
}

// A thick-walled box: the cap is an annulus, so only CDT closes it.
void test_nested_loops()
{
    Fixture f;
    const ages_geom_mesh outer = f.box(FVector3d(0, 0, 0), FVector3d(2, 2, 2));
    const ages_geom_mesh inner = f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1));
    FDynamicMesh3 hollow = f.mesh(outer);
    {
        FDynamicMesh3 cavity = f.mesh(inner);
        cavity.ReverseOrientation();
        FDynamicMeshEditor editor(&hollow);
        FMeshIndexMappings mappings;
        editor.AppendMesh(&cavity, mappings);
    }
    f.mesh(outer) = hollow;
    CHECK(near(volume(f.mesh(outer)), 64 - 8, 1e-9));
    check_cut(f, outer, FVector3d(0.25, 0, 0), FVector3d(1, 0, 0), AGES_GEOM_CAP_CDT);
    check_cut(f, outer, FVector3d(0.1, -0.2, 0.3), FVector3d(1, 2, 3).GetSafeNormal(), AGES_GEOM_CAP_CDT);
    std::printf("AGES-PASS geom plane cut: nested loops cap closed\n");
}

void test_options()
{
    Fixture f;
    const ages_geom_mesh mesh = f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1));
    const ages_geom_mesh other = f.create();

    // No cap: open on both sides, and that is not a warning.
    ages_geom_plane_cut_opts opts = cut_opts(mesh, other, FVector3d(0, 0, 0), FVector3d(0, 1, 0), AGES_GEOM_CAP_NONE);
    CHECK(f.api->op_plane_cut(f.ctx, &opts, &f.exec) == AGES_OK);
    CHECK(f.report.counts[0] == 1 && f.report.counts[1] == 0);
    CHECK(boundary_edges(f.mesh(mesh)) > 0 && boundary_edges(f.mesh(other)) > 0);

    // Cap material and group.
    const ages_geom_mesh tagged = f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1));
    opts = cut_opts(tagged, ages_geom_mesh{0}, FVector3d(0, 0, 0), FVector3d(0, 1, 0), AGES_GEOM_CAP_CDT);
    opts.cap_material_id = 3;
    opts.cap_group = 77;
    CHECK(f.api->op_plane_cut(f.ctx, &opts, &f.exec) == AGES_OK);
    int caps = 0;
    const FDynamicMesh3& result = f.mesh(tagged);
    for (int tid : result.TriangleIndicesItr()) {
        const bool cap = result.Attributes()->GetMaterialID()->GetValue(tid) == 3;
        CHECK(cap == (result.GetTriangleGroup(tid) == 77));
        if (!cap) continue;
        ++caps;
        CHECK(result.Attributes()->PrimaryUV()->IsSetTriangle(tid));
        // The cap faces away from the kept side.
        const FVector3f n = result.Attributes()->PrimaryNormals()->GetElement(
            result.Attributes()->PrimaryNormals()->GetTriangle(tid).A);
        CHECK(n.Y < -0.99f);
        CHECK(result.GetTriNormal(tid).Y < -0.99);
    }
    CHECK(caps >= 2);

    // Invalid options change nothing.
    const uint64_t before = hash_mesh(f.mesh(mesh));
    opts = cut_opts(mesh, other, FVector3d(0, 0, 0), FVector3d(0, 2, 0), AGES_GEOM_CAP_CDT);
    CHECK(f.api->op_plane_cut(f.ctx, &opts, nullptr) == AGES_ERR_INVALID_ARG);
    opts = cut_opts(mesh, mesh, FVector3d(0, 0, 0), FVector3d(0, 1, 0), AGES_GEOM_CAP_CDT);
    CHECK(f.api->op_plane_cut(f.ctx, &opts, nullptr) == AGES_ERR_INVALID_ARG);
    opts = cut_opts(mesh, ages_geom_mesh{12345}, FVector3d(0, 0, 0), FVector3d(0, 1, 0), AGES_GEOM_CAP_CDT);
    CHECK(f.api->op_plane_cut(f.ctx, &opts, nullptr) == AGES_ERR_INVALID_HANDLE);
    opts = cut_opts(mesh, other, FVector3d(0, 0, 0), FVector3d(0, 1, 0), 9);
    CHECK(f.api->op_plane_cut(f.ctx, &opts, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(f.api->op_plane_cut(f.ctx, nullptr, nullptr) == AGES_ERR_INVALID_ARG);
    int32_t cancel = 1;
    ages_geom_exec cancelled = f.exec;
    cancelled.cancel = &cancel;
    opts = cut_opts(mesh, other, FVector3d(0, 0, 0), FVector3d(1, 0, 0), AGES_GEOM_CAP_CDT);
    CHECK(f.api->op_plane_cut(f.ctx, &opts, &cancelled) == AGES_GEOM_ERR_CANCELLED);
    CHECK(hash_mesh(f.mesh(mesh)) == before);
    std::printf("AGES-PASS geom plane cut: options, errors, cancel\n");
}

void test_parallel()
{
    uint64_t hashes[2][2];
    for (int run = 0; run < 2; ++run) {
        Fixture f(run == 0 ? 0 : 4);
        const ages_geom_mesh mesh = f.sphere(FVector3d(0, 0, 0), 1.0, 80);
        const ages_geom_mesh other = f.create();
        const ages_geom_plane_cut_opts opts =
            cut_opts(mesh, other, FVector3d(0.1, 0.05, 0), FVector3d(2, 1, 1).GetSafeNormal(), AGES_GEOM_CAP_CDT);
        CHECK(f.api->op_plane_cut(f.ctx, &opts, &f.exec) == AGES_OK);
        hashes[run][0] = hash_mesh(f.mesh(mesh));
        hashes[run][1] = hash_mesh(f.mesh(other));
        if (run == 1) CHECK(f.host.parallel_calls.load() > 0);
    }
    CHECK(hashes[0][0] == hashes[1][0] && hashes[0][1] == hashes[1][1]);
    std::printf("AGES-PASS geom plane cut: serial == parallel\n");
}

}  // namespace

int main()
{
    test_cuts();
    test_nested_loops();
    test_options();
    test_parallel();
    return 0;
}
