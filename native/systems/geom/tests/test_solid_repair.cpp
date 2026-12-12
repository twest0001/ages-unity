// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Fill holes, weld, orient, components, extract and convex hull.
#include <vector>

#include "test_solid_util.hpp"

using namespace solidtest;

namespace {

template <class T>
T make_opts(uint32_t version)
{
    T opts{};
    opts.size = sizeof(opts);
    opts.version = version;
    return opts;
}

// Gives every triangle its own three vertices: a cube cracked along every edge.
void crack(FDynamicMesh3& mesh)
{
    FDynamicMesh3 cracked;
    cracked.EnableTriangleGroups(0);
    for (int tid : mesh.TriangleIndicesItr()) {
        FVector3d a, b, c;
        mesh.GetTriVertices(tid, a, b, c);
        const int va = cracked.AppendVertex(a);
        const int vb = cracked.AppendVertex(b);
        const int vc = cracked.AppendVertex(c);
        CHECK(cracked.AppendTriangle(va, vb, vc, mesh.GetTriangleGroup(tid)) >= 0);
    }
    mesh = cracked;
}

void test_weld()
{
    Fixture f;
    const ages_geom_mesh box = f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1), 5);
    const double expected = volume(f.mesh(box));
    crack(f.mesh(box));
    CHECK(boundary_edges(f.mesh(box)) == f.mesh(box).EdgeCount());

    ages_geom_weld_opts opts = make_opts<ages_geom_weld_opts>(AGES_GEOM_WELD_OPTS_VERSION);
    opts.mesh = box;
    CHECK(f.api->op_weld(f.ctx, &opts, &f.exec) == AGES_OK);
    CHECK(valid(f.mesh(box)) && boundary_edges(f.mesh(box)) == 0);
    CHECK(f.report.counts[0] > 0 && f.report.counts[1] == 0);
    CHECK(near(volume(f.mesh(box)), expected, 1e-9));

    opts.tolerance = -1;
    CHECK(f.api->op_weld(f.ctx, &opts, nullptr) == AGES_ERR_INVALID_ARG);
    std::printf("AGES-PASS geom weld: cracked cube closed\n");
}

void test_orient()
{
    Fixture f;
    const ages_geom_mesh sphere = f.sphere(FVector3d(0, 0, 0), 1.0, 20);
    const double outward = volume(f.mesh(sphere));
    CHECK(outward > 0);

    // Inside out.
    f.mesh(sphere).ReverseOrientation();
    ages_geom_orient_opts opts = make_opts<ages_geom_orient_opts>(AGES_GEOM_ORIENT_OPTS_VERSION);
    opts.mesh = sphere;
    CHECK(f.api->op_orient(f.ctx, &opts, &f.exec) == AGES_OK);
    CHECK(near(volume(f.mesh(sphere)), outward, 1e-9));
    CHECK(f.report.counts[0] == f.mesh(sphere).TriangleCount());
    CHECK(valid(f.mesh(sphere)));

    // Already outward: nothing flips.
    CHECK(f.api->op_orient(f.ctx, &opts, &f.exec) == AGES_OK && f.report.counts[0] == 0);
    opts.flags = AGES_GEOM_ORIENT_INVERT;
    CHECK(f.api->op_orient(f.ctx, &opts, &f.exec) == AGES_OK);
    CHECK(near(volume(f.mesh(sphere)), -outward, 1e-9));
    opts.flags = 64;
    CHECK(f.api->op_orient(f.ctx, &opts, nullptr) == AGES_ERR_INVALID_ARG);
    std::printf("AGES-PASS geom orient: inside-out sphere turned outward\n");
}

void test_components_extract()
{
    Fixture f;
    const ages_geom_mesh a = f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1));
    const ages_geom_mesh b = f.box(FVector3d(5, 0, 0), FVector3d(1, 2, 1), 3);
    {
        FDynamicMeshEditor editor(&f.mesh(a));
        FMeshIndexMappings mappings;
        editor.AppendMesh(&f.mesh(b), mappings);
    }
    const double total = volume(f.mesh(a));
    const int triangles = f.mesh(a).TriangleCount();

    for (const int key : {AGES_GEOM_KEY_GROUP, AGES_GEOM_KEY_MATERIAL}) {
        ages_geom_components_opts components = make_opts<ages_geom_components_opts>(AGES_GEOM_COMPONENTS_OPTS_VERSION);
        components.mesh = a;
        components.key = key;
        CHECK(f.api->op_components(f.ctx, &components, &f.exec) == AGES_OK);
        CHECK(f.report.counts[0] == 2);

        const ages_geom_mesh out = f.create();
        const ages_geom_mesh rest = f.create();
        f.mesh(rest) = f.mesh(a);
        ages_geom_extract_opts extract = make_opts<ages_geom_extract_opts>(AGES_GEOM_EXTRACT_OPTS_VERSION);
        extract.mesh = rest;
        extract.out = out;
        extract.key = key;
        extract.value = 1;
        extract.flags = AGES_GEOM_EXTRACT_REMOVE;
        CHECK(f.api->op_extract(f.ctx, &extract, &f.exec) == AGES_OK);
        const FDynamicMesh3& second = f.mesh(out);
        const FDynamicMesh3& first = f.mesh(rest);
        CHECK(valid(first) && valid(second));
        CHECK(boundary_edges(first) == 0 && boundary_edges(second) == 0);
        CHECK(second.TriangleCount() == f.report.counts[0]);
        CHECK(first.TriangleCount() + second.TriangleCount() == triangles);
        CHECK(near(volume(first) + volume(second), total, 1e-9));
        // Component 0 holds the lowest triangle id: the first box.
        CHECK(near(volume(first), 8, 1e-9));
        CHECK(second.HasAttributes() && second.Attributes()->PrimaryUV() != nullptr);

        extract.mesh = out;
        CHECK(f.api->op_extract(f.ctx, &extract, nullptr) == AGES_ERR_INVALID_ARG);
        CHECK(f.api->mesh_destroy(f.ctx, out) == AGES_OK && f.api->mesh_destroy(f.ctx, rest) == AGES_OK);
    }
    std::printf("AGES-PASS geom components and extract: round trip\n");
}

void test_hull()
{
    Fixture f;
    Random random(7);
    TArray<ages_vec3> points;
    for (int i = 0; i < 500; ++i) {
        points.Add(ages_vec3{(float)random.uniform(-1, 1), (float)random.uniform(-2, 2), (float)random.uniform(-1, 1)});
    }
    const ages_geom_mesh out = f.create();
    ages_geom_hull_opts opts = make_opts<ages_geom_hull_opts>(AGES_GEOM_HULL_OPTS_VERSION);
    opts.out = out;
    opts.points = ages_cview{points.GetData(), (uint64_t)points.Num(), sizeof(ages_vec3), 0};
    CHECK(f.api->op_convex_hull(f.ctx, &opts, &f.exec) == AGES_OK);
    const FDynamicMesh3& hull = f.mesh(out);
    CHECK(valid(hull) && boundary_edges(hull) == 0 && volume(hull) > 0);
    CHECK(hull.VertexCount() == f.report.counts[0]);

    // Support in 64 directions equals brute force.
    for (int d = 0; d < 64; ++d) {
        const FVector3d dir(random.uniform(-1, 1), random.uniform(-1, 1), random.uniform(-1, 1));
        double brute = -1e30, from_hull = -1e30;
        for (const ages_vec3& p : points) brute = FMath::Max(brute, dir.Dot(FVector3d(p.x, p.y, p.z)));
        for (int vid : hull.VertexIndicesItr()) from_hull = FMath::Max(from_hull, dir.Dot(hull.GetVertex(vid)));
        CHECK(fabs(brute - from_hull) < 1e-9);
    }

    // Simplified hull.
    opts.max_vertices = 12;
    CHECK(f.api->op_convex_hull(f.ctx, &opts, &f.exec) == AGES_OK);
    CHECK(f.mesh(out).VertexCount() <= 12 && boundary_edges(f.mesh(out)) == 0 && valid(f.mesh(out)));

    // From a mesh, into the same mesh.
    const ages_geom_mesh box = f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1), 6);
    opts.out = box;
    opts.mesh = box;
    opts.max_vertices = 0;
    CHECK(f.api->op_convex_hull(f.ctx, &opts, &f.exec) == AGES_OK);
    CHECK(near(volume(f.mesh(box)), 8, 1e-9) && boundary_edges(f.mesh(box)) == 0);

    // Coplanar, collinear and too few points fail and change nothing.
    const uint64_t before = hash_mesh(f.mesh(box));
    opts.mesh = ages_geom_mesh{0};
    TArray<ages_vec3> flat;
    for (int i = 0; i < 50; ++i) flat.Add(ages_vec3{(float)random.uniform(-1, 1), 0, (float)random.uniform(-1, 1)});
    opts.points = ages_cview{flat.GetData(), (uint64_t)flat.Num(), sizeof(ages_vec3), 0};
    CHECK(f.api->op_convex_hull(f.ctx, &opts, nullptr) == AGES_GEOM_ERR_FAILED);
    for (int i = 0; i < flat.Num(); ++i) flat[i] = ages_vec3{(float)i, (float)i, (float)i};
    CHECK(f.api->op_convex_hull(f.ctx, &opts, nullptr) == AGES_GEOM_ERR_FAILED);
    opts.points.count = 3;
    CHECK(f.api->op_convex_hull(f.ctx, &opts, nullptr) == AGES_GEOM_ERR_FAILED);
    flat[0].x = NAN;
    opts.points.count = flat.Num();
    CHECK(f.api->op_convex_hull(f.ctx, &opts, nullptr) == AGES_ERR_INVALID_ARG);
    CHECK(hash_mesh(f.mesh(box)) == before);
    std::printf("AGES-PASS geom convex hull: support equals brute force, degenerate input fails\n");
}

// Removes the one-ring of a few vertices.
void punch_holes(FDynamicMesh3& mesh, int holes)
{
    TArray<int> centres;
    for (int vid : mesh.VertexIndicesItr()) centres.Add(vid);
    for (int i = 0; i < holes; ++i) {
        const int vid = centres[(i * centres.Num()) / holes + 3];
        TArray<int> triangles;
        for (int tid : mesh.VtxTrianglesItr(vid)) triangles.Add(tid);
        for (int tid : triangles) mesh.RemoveTriangle(tid);
    }
}

void test_fill_holes()
{
    Fixture f;
    const int methods[] = {AGES_GEOM_FILL_MINIMAL, AGES_GEOM_FILL_FAN, AGES_GEOM_FILL_EAR_CLIP, AGES_GEOM_FILL_PLANAR,
                           AGES_GEOM_FILL_SMOOTH};
    for (int method : methods) {
        const ages_geom_mesh sphere = f.sphere(FVector3d(0, 0, 0), 1.0, 20);
        const double full = volume(f.mesh(sphere));
        punch_holes(f.mesh(sphere), 4);
        CHECK(boundary_edges(f.mesh(sphere)) > 0);

        ages_geom_fill_holes_opts opts = make_opts<ages_geom_fill_holes_opts>(AGES_GEOM_FILL_HOLES_OPTS_VERSION);
        opts.mesh = sphere;
        opts.method = method;
        opts.material_id = -1;
        opts.group = -1;
        const ages_result result = f.api->op_fill_holes(f.ctx, &opts, &f.exec);
        if (result != AGES_OK || f.report.counts[0] != 4) {
            std::fprintf(stderr, "method %d: result %d filled %lld left %lld\n", method, result,
                         (long long)f.report.counts[0], (long long)f.report.counts[1]);
        }
        CHECK(result == AGES_OK);
        CHECK(f.report.counts[0] == 4 && f.report.counts[1] == 0);
        CHECK(valid(f.mesh(sphere)) && boundary_edges(f.mesh(sphere)) == 0);
        CHECK(near(volume(f.mesh(sphere)), full, 0.1) && volume(f.mesh(sphere)) > 0);
    }

    // Holes over the edge limit stay, with a warning.
    const ages_geom_mesh sphere = f.sphere(FVector3d(0, 0, 0), 1.0, 20);
    punch_holes(f.mesh(sphere), 3);
    ages_geom_fill_holes_opts opts = make_opts<ages_geom_fill_holes_opts>(AGES_GEOM_FILL_HOLES_OPTS_VERSION);
    opts.mesh = sphere;
    opts.material_id = -1;
    opts.group = -1;
    opts.max_hole_edges = 3;
    CHECK(f.api->op_fill_holes(f.ctx, &opts, &f.exec) == AGES_GEOM_PARTIAL);
    CHECK(f.report.counts[0] == 0 && f.report.counts[1] == 3);
    CHECK(f.report.warnings == AGES_GEOM_WARN_HOLES_NOT_FILLED);
    opts.method = 9;
    CHECK(f.api->op_fill_holes(f.ctx, &opts, nullptr) == AGES_ERR_INVALID_ARG);
    std::printf("AGES-PASS geom fill holes: sphere closed by every method\n");
}

// A unit sphere with the cap above z = 0.6 cut away.
ages_geom_mesh open_sphere(Fixture& f, int n)
{
    const ages_geom_mesh sphere = f.sphere(FVector3d(0, 0, 0), 1.0, n);
    FDynamicMesh3& mesh = f.mesh(sphere);
    TArray<int> cap;
    for (int tid : mesh.TriangleIndicesItr()) {
        if (mesh.GetTriCentroid(tid).Z > 0.6) cap.Add(tid);
    }
    for (int tid : cap) mesh.RemoveTriangle(tid);
    return sphere;
}

ages_geom_fill_holes_opts smooth_opts(ages_geom_mesh mesh)
{
    ages_geom_fill_holes_opts opts = make_opts<ages_geom_fill_holes_opts>(AGES_GEOM_FILL_HOLES_OPTS_VERSION);
    opts.mesh = mesh;
    opts.method = AGES_GEOM_FILL_SMOOTH;
    opts.material_id = -1;
    opts.group = -1;
    return opts;
}

void test_fill_smooth()
{
    Fixture f;
    const double full = volume(f.mesh(f.sphere(FVector3d(0, 0, 0), 1.0, 32)));

    // A flat cap loses the volume above the cut; a smooth fill bulges back.
    const ages_geom_mesh flat = open_sphere(f, 32);
    ages_geom_fill_holes_opts opts = smooth_opts(flat);
    opts.method = AGES_GEOM_FILL_PLANAR;
    CHECK(f.api->op_fill_holes(f.ctx, &opts, &f.exec) == AGES_OK);

    const ages_geom_mesh smooth = open_sphere(f, 32);
    const int open_vertices = f.mesh(smooth).VertexCount();
    opts = smooth_opts(smooth);
    CHECK(f.api->op_fill_holes(f.ctx, &opts, &f.exec) == AGES_OK);
    const FDynamicMesh3& mesh = f.mesh(smooth);
    CHECK(f.report.counts[0] == 1 && f.report.counts[1] == 0);
    CHECK(valid(mesh) && boundary_edges(mesh) == 0);
    CHECK(mesh.VertexCount() > open_vertices + 10);  // the fill was remeshed
    double top = -1;
    for (int vid : mesh.VertexIndicesItr()) top = FMath::Max(top, mesh.GetVertex(vid).Z);
    std::printf("  smooth volume %.4f, flat %.4f, sphere %.4f, top %.4f\n", volume(mesh), volume(f.mesh(flat)), full, top);
    CHECK(volume(mesh) > volume(f.mesh(flat)) && volume(mesh) < 1.05 * full);
    CHECK(top > 0.62);

    // The same shape at any size of model.
    for (const double scale : {0.001, 100.0}) {
        const ages_geom_mesh scaled = open_sphere(f, 32);
        for (int vid : f.mesh(scaled).VertexIndicesItr()) {
            f.mesh(scaled).SetVertex(vid, f.mesh(scaled).GetVertex(vid) * scale);
        }
        opts = smooth_opts(scaled);
        CHECK(f.api->op_fill_holes(f.ctx, &opts, &f.exec) == AGES_OK);
        CHECK(near(volume(f.mesh(scaled)), volume(mesh) * scale * scale * scale, 1e-3));
    }

    // A mesh without polygroups still reports and finishes its fill.
    for (const int group : {-1, 5}) {
        const ages_geom_mesh bare = open_sphere(f, 24);
        f.mesh(bare).DiscardTriangleGroups();
        opts = smooth_opts(bare);
        opts.group = group;
        CHECK(f.api->op_fill_holes(f.ctx, &opts, &f.exec) == AGES_OK && f.report.counts[0] == 1);
        CHECK(valid(f.mesh(bare)) && boundary_edges(f.mesh(bare)) == 0);
    }

    // A loop that has collapsed to a point, and one half collapsed.
    for (const int every : {1, 2}) {
        const ages_geom_mesh pinched = open_sphere(f, 16);
        FDynamicMesh3& m = f.mesh(pinched);
        int n = 0;
        FVector3d target(0, 0, 0.6);
        for (int vid : m.VertexIndicesItr()) {
            if (m.IsBoundaryVertex(vid) && (n++ % every) == 0) m.SetVertex(vid, target);
        }
        opts = smooth_opts(pinched);
        CHECK(f.api->op_fill_holes(f.ctx, &opts, &f.exec) >= 0);
        CHECK(valid(f.mesh(pinched)) && boundary_edges(f.mesh(pinched)) == 0);
    }

    // Cancel leaves the mesh untouched.
    const ages_geom_mesh kept = open_sphere(f, 24);
    const uint64_t before = hash_mesh(f.mesh(kept));
    const int32_t cancel = 1;
    ages_geom_exec cancelled = f.exec;
    cancelled.cancel = &cancel;
    opts = smooth_opts(kept);
    CHECK(f.api->op_fill_holes(f.ctx, &opts, &cancelled) == AGES_GEOM_ERR_CANCELLED);
    CHECK(hash_mesh(f.mesh(kept)) == before);
    std::printf("AGES-PASS geom smooth fill: restores curvature; degenerate loops and cancel\n");
}

// Every repair operation on meshes large enough to fan out; hashes must not depend on threading.
void test_parallel()
{
    std::vector<uint64_t> hashes[2];  // not TArray: the fixtures check the host's live allocations
    for (int run = 0; run < 2; ++run) {
        Fixture f(run == 0 ? 0 : 4);
        const ages_geom_mesh sphere = f.sphere(FVector3d(0, 0, 0), 1.0, 60);
        const ages_geom_mesh other = f.sphere(FVector3d(5, 0, 0), 0.5, 40);
        f.mesh(other).ReverseOrientation();
        CHECK(f.api->mesh_append(f.ctx, sphere, other, nullptr) == AGES_OK);
        punch_holes(f.mesh(sphere), 5);
        auto keep = [&](ages_geom_mesh mesh) { hashes[run].push_back(hash_mesh(f.mesh(mesh))); };

        ages_geom_fill_holes_opts fill = make_opts<ages_geom_fill_holes_opts>(AGES_GEOM_FILL_HOLES_OPTS_VERSION);
        fill.mesh = sphere;
        fill.method = AGES_GEOM_FILL_PLANAR;
        fill.material_id = -1;
        fill.group = -1;
        CHECK(f.api->op_fill_holes(f.ctx, &fill, &f.exec) >= 0);
        keep(sphere);

        const ages_geom_mesh open = open_sphere(f, 80);
        ages_geom_fill_holes_opts smooth = smooth_opts(open);
        CHECK(f.api->op_fill_holes(f.ctx, &smooth, &f.exec) == AGES_OK);
        keep(open);

        ages_geom_orient_opts orient = make_opts<ages_geom_orient_opts>(AGES_GEOM_ORIENT_OPTS_VERSION);
        orient.mesh = sphere;
        CHECK(f.api->op_orient(f.ctx, &orient, &f.exec) >= 0);
        keep(sphere);

        const ages_geom_mesh box = f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1), 24);
        crack(f.mesh(box));
        ages_geom_weld_opts weld = make_opts<ages_geom_weld_opts>(AGES_GEOM_WELD_OPTS_VERSION);
        weld.mesh = box;
        CHECK(f.api->op_weld(f.ctx, &weld, &f.exec) >= 0);
        keep(box);

        ages_geom_components_opts components = make_opts<ages_geom_components_opts>(AGES_GEOM_COMPONENTS_OPTS_VERSION);
        components.mesh = sphere;
        components.key = AGES_GEOM_KEY_GROUP;
        CHECK(f.api->op_components(f.ctx, &components, &f.exec) >= 0);
        keep(sphere);

        const ages_geom_mesh out = f.create();
        ages_geom_extract_opts extract = make_opts<ages_geom_extract_opts>(AGES_GEOM_EXTRACT_OPTS_VERSION);
        extract.mesh = sphere;
        extract.out = out;
        extract.key = AGES_GEOM_KEY_GROUP;
        extract.value = 1;
        CHECK(f.api->op_extract(f.ctx, &extract, &f.exec) >= 0);
        keep(out);

        ages_geom_hull_opts hull = make_opts<ages_geom_hull_opts>(AGES_GEOM_HULL_OPTS_VERSION);
        hull.mesh = sphere;
        hull.out = out;
        CHECK(f.api->op_convex_hull(f.ctx, &hull, &f.exec) >= 0);
        keep(out);
        if (run == 1) CHECK(f.host.parallel_calls.load() > 0);
    }
    CHECK(hashes[0] == hashes[1]);
    std::printf("AGES-PASS geom repair: serial == parallel\n");
}

}  // namespace

int main()
{
    test_fill_holes();
    test_fill_smooth();
    test_weld();
    test_orient();
    test_components_extract();
    test_hull();
    test_parallel();
    return 0;
}
