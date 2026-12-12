// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Voxel operations: marching cubes, solidify, morphology and signed distance fields.

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <vector>

#include "test_solid_util.hpp"

#include "Selections/MeshConnectedComponents.h"

using namespace solidtest;

namespace {

const double kPi = 3.14159265358979323846;

double ball(double radius)
{
    return 4.0 / 3.0 * kPi * radius * radius * radius;
}

int components(const FDynamicMesh3& mesh)
{
    FMeshConnectedComponents found(&mesh);
    found.FindConnectedTriangles();
    return found.Num();
}

// A sphere's analytic signed distance sampled on an n^3 grid that spans [-half, half].
struct SphereGrid {
    std::vector<float> values;
    ages_geom_grid grid{};

    SphereGrid(uint32_t n, double half, double radius)
    {
        const float cell = (float)(2 * half / (n - 1));
        grid.origin = {(float)-half, (float)-half, (float)-half};
        grid.cell_size = cell;
        grid.nx = grid.ny = grid.nz = n;
        values.reserve((size_t)n * n * n);
        for (uint32_t k = 0; k < n; ++k) {
            for (uint32_t j = 0; j < n; ++j) {
                for (uint32_t i = 0; i < n; ++i) {
                    const double x = grid.origin.x + i * (double)cell;
                    const double y = grid.origin.y + j * (double)cell;
                    const double z = grid.origin.z + k * (double)cell;
                    values.push_back((float)(sqrt(x * x + y * y + z * z) - radius));
                }
            }
        }
        grid.values.data = values.data();
        grid.values.count = values.size();
        grid.values.stride = sizeof(float);
    }
};

ages_geom_marching_cubes_opts marching_opts(ages_geom_mesh out, const ages_geom_grid& grid)
{
    ages_geom_marching_cubes_opts opts{};
    opts.size = sizeof(opts);
    opts.version = AGES_GEOM_MARCHING_CUBES_OPTS_VERSION;
    opts.out = out;
    opts.grid = grid;
    return opts;
}

ages_geom_solidify_opts solidify_opts(ages_geom_mesh mesh, ages_geom_mesh out)
{
    ages_geom_solidify_opts opts{};
    opts.size = sizeof(opts);
    opts.version = AGES_GEOM_SOLIDIFY_OPTS_VERSION;
    opts.mesh = mesh;
    opts.out = out;
    return opts;
}

ages_geom_morphology_opts morphology_opts(ages_geom_mesh mesh, ages_geom_mesh out, int operation, double distance)
{
    ages_geom_morphology_opts opts{};
    opts.size = sizeof(opts);
    opts.version = AGES_GEOM_MORPHOLOGY_OPTS_VERSION;
    opts.mesh = mesh;
    opts.out = out;
    opts.operation = operation;
    opts.distance = distance;
    return opts;
}

void check_closed(const FDynamicMesh3& mesh)
{
    CHECK(mesh.TriangleCount() > 0);
    CHECK(valid(mesh));
    CHECK(boundary_edges(mesh) == 0);
}

void test_marching_cubes()
{
    Fixture f;
    // The same sphere at two scales: results must not depend on the grid's units.
    for (const double scale : {1.0, 1e-4}) {
        const double radius = 1.3 * scale;
        SphereGrid sphere(40, 2 * scale, radius);
        for (const int steps : {0, 6}) {
            const ages_geom_mesh out = f.create();
            ages_geom_marching_cubes_opts opts = marching_opts(out, sphere.grid);
            opts.root_steps = steps;
            CHECK(f.api->op_marching_cubes(f.ctx, &opts, &f.exec) == AGES_OK);
            const FDynamicMesh3& m = f.mesh(out);
            check_closed(m);
            CHECK(components(m) == 1);
            const double cell = sphere.grid.cell_size;
            for (int vid : m.VertexIndicesItr()) CHECK(fabs(m.GetVertex(vid).Length() - radius) < cell);
            for (int tid : m.TriangleIndicesItr()) CHECK(fabs(m.GetTriCentroid(tid).Length() - radius) < cell);
            // Positive volume: the surface faces outward.
            CHECK(near(volume(m), ball(radius), 0.02));
        }
    }

    // A shifted iso value offsets the surface.
    SphereGrid sphere(32, 2, 1);
    const ages_geom_mesh out = f.create();
    ages_geom_marching_cubes_opts opts = marching_opts(out, sphere.grid);
    opts.iso_value = 0.5f;
    CHECK(f.api->op_marching_cubes(f.ctx, &opts, &f.exec) == AGES_OK);
    CHECK(near(volume(f.mesh(out)), ball(1.5), 0.02));

    // A rejected call leaves the output alone.
    const uint64_t before = hash_mesh(f.mesh(out));
    ages_geom_marching_cubes_opts bad = opts;
    bad.grid.nx = 1;
    CHECK(f.api->op_marching_cubes(f.ctx, &bad, &f.exec) == AGES_ERR_INVALID_ARG);
    bad = opts;
    bad.grid.cell_size = 0;
    CHECK(f.api->op_marching_cubes(f.ctx, &bad, &f.exec) == AGES_ERR_INVALID_ARG);
    bad = opts;
    bad.grid.values.count -= 1;
    CHECK(f.api->op_marching_cubes(f.ctx, &bad, &f.exec) == AGES_ERR_INVALID_ARG);
    bad = opts;
    bad.grid.nx = 5000;
    CHECK(f.api->op_marching_cubes(f.ctx, &bad, &f.exec) == AGES_GEOM_ERR_TOO_LARGE);
    bad = opts;
    bad.grid.nx = bad.grid.ny = bad.grid.nz = 2048;
    CHECK(f.api->op_marching_cubes(f.ctx, &bad, &f.exec) == AGES_GEOM_ERR_TOO_LARGE);
    sphere.values[100] = NAN;
    CHECK(f.api->op_marching_cubes(f.ctx, &opts, &f.exec) == AGES_ERR_INVALID_ARG);
    sphere.values[100] = 1;
    int32_t cancel = 1;
    f.exec.cancel = &cancel;
    CHECK(f.api->op_marching_cubes(f.ctx, &opts, &f.exec) == AGES_GEOM_ERR_CANCELLED);
    f.exec.cancel = nullptr;
    CHECK(hash_mesh(f.mesh(out)) == before);
    printf("AGES-PASS geom marching cubes: closed sphere within a cell at two scales\n");
}

// Two overlapping boxes in one mesh; their union has volume 16 - 2.55.
ages_geom_mesh two_boxes(Fixture& f)
{
    const ages_geom_mesh a = f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1), 5);
    const ages_geom_mesh b = f.box(FVector3d(1, 0.5, 0.3), FVector3d(1, 1, 1), 5);
    CHECK(f.api->mesh_append(f.ctx, a, b, nullptr) == AGES_OK);
    return a;
}

void test_solidify()
{
    Fixture f;
    const ages_geom_mesh input = two_boxes(f);
    const ages_geom_mesh out = f.create();
    ages_geom_solidify_opts opts = solidify_opts(input, out);
    CHECK(f.api->op_solidify(f.ctx, &opts, &f.exec) == AGES_OK);
    check_closed(f.mesh(out));
    CHECK(components(f.mesh(out)) == 1);
    CHECK(near(volume(f.mesh(out)), 13.45, 0.05));

    // An open input (a box without two triangles) comes out closed, in place.
    const ages_geom_mesh open = f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1), 9);
    CHECK(f.mesh(open).RemoveTriangle(0) == EMeshResult::Ok);
    CHECK(f.mesh(open).RemoveTriangle(1) == EMeshResult::Ok);
    opts = solidify_opts(open, ages_geom_mesh{AGES_NULL_ID});
    CHECK(f.api->op_solidify(f.ctx, &opts, &f.exec) == AGES_OK);
    check_closed(f.mesh(open));
    CHECK(near(volume(f.mesh(open)), 8, 0.1));

    // Nothing inside: an error, and the mesh is kept.
    const ages_geom_mesh sheet = f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1), 3);
    FDynamicMesh3& s = f.mesh(sheet);
    for (int tid = 0; tid < s.MaxTriangleID(); ++tid) {
        if (s.IsTriangle(tid) && s.GetTriCentroid(tid).Z < 0.99) s.RemoveTriangle(tid);
    }
    const uint64_t before = hash_mesh(s);
    opts = solidify_opts(sheet, ages_geom_mesh{AGES_NULL_ID});
    opts.winding_threshold = 0.9;
    CHECK(f.api->op_solidify(f.ctx, &opts, &f.exec) == AGES_GEOM_ERR_FAILED);
    CHECK(hash_mesh(f.mesh(sheet)) == before);

    // A cell size far too small for the bounds is coarsened or refused, never run.
    opts = solidify_opts(input, out);
    opts.cell_size = 1e-12;
    CHECK(f.api->op_solidify(f.ctx, &opts, &f.exec) == AGES_GEOM_ERR_TOO_LARGE);
    opts = solidify_opts(input, out);
    opts.cell_size = -1;
    CHECK(f.api->op_solidify(f.ctx, &opts, &f.exec) == AGES_ERR_INVALID_ARG);

    const ages_geom_mesh empty = f.create();
    opts = solidify_opts(empty, out);
    CHECK(f.api->op_solidify(f.ctx, &opts, &f.exec) == AGES_OK);
    CHECK(f.mesh(out).TriangleCount() == 0);
    printf("AGES-PASS geom solidify: overlapping and open input give one closed surface\n");
}

double morph(Fixture& f, ages_geom_mesh input, int operation, double distance, ages_geom_mesh out)
{
    ages_geom_morphology_opts opts = morphology_opts(input, out, operation, distance);
    CHECK(f.api->op_morphology(f.ctx, &opts, &f.exec) == AGES_OK);
    check_closed(f.mesh(out));
    return volume(f.mesh(out));
}

void test_morphology()
{
    Fixture f;
    const ages_geom_mesh out = f.create();
    for (const double scale : {1.0, 1e-4}) {
        const ages_geom_mesh sphere = f.sphere(FVector3d(0, 0, 0), scale, 24);
        const double v0 = volume(f.mesh(sphere));
        const double grown = morph(f, sphere, AGES_GEOM_MORPH_DILATE, 0.2 * scale, out);
        CHECK(grown > v0 && near(grown, ball(1.2 * scale), 0.05));
        const double shrunk = morph(f, sphere, AGES_GEOM_MORPH_CONTRACT, 0.2 * scale, out);
        CHECK(shrunk < v0 && near(shrunk, ball(0.8 * scale), 0.05));
        CHECK(near(morph(f, sphere, AGES_GEOM_MORPH_CLOSE, 0.2 * scale, out), v0, 0.05));
        CHECK(near(morph(f, sphere, AGES_GEOM_MORPH_OPEN, 0.2 * scale, out), v0, 0.05));
    }

    // Closing bridges a gap narrower than twice the distance.
    const ages_geom_mesh pair = f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1), 5);
    const ages_geom_mesh other = f.box(FVector3d(2.1, 0, 0), FVector3d(1, 1, 1), 5);
    CHECK(f.api->mesh_append(f.ctx, pair, other, nullptr) == AGES_OK);
    morph(f, pair, AGES_GEOM_MORPH_CLOSE, 0.2, out);
    CHECK(components(f.mesh(out)) == 1);

    // Contracting past the middle leaves nothing.
    const ages_geom_mesh small = f.sphere(FVector3d(0, 0, 0), 1, 16);
    ages_geom_morphology_opts opts = morphology_opts(small, out, AGES_GEOM_MORPH_CONTRACT, 2);
    CHECK(f.api->op_morphology(f.ctx, &opts, &f.exec) == AGES_OK);
    CHECK(f.mesh(out).TriangleCount() == 0);

    // Very fine cells are coarsened (and reported) or refused.
    opts = morphology_opts(small, out, AGES_GEOM_MORPH_DILATE, 0.1);
    opts.grid_cell_size = 1e-9;
    const ages_result fine = f.api->op_morphology(f.ctx, &opts, &f.exec);
    CHECK(fine == AGES_GEOM_ERR_TOO_LARGE);
    opts = morphology_opts(small, out, AGES_GEOM_MORPH_DILATE, 0);
    CHECK(f.api->op_morphology(f.ctx, &opts, &f.exec) == AGES_ERR_INVALID_ARG);
    opts = morphology_opts(small, out, 4, 0.1);
    CHECK(f.api->op_morphology(f.ctx, &opts, &f.exec) == AGES_ERR_INVALID_ARG);
    int32_t cancel = 1;
    f.exec.cancel = &cancel;
    opts = morphology_opts(small, out, AGES_GEOM_MORPH_CLOSE, 0.1);
    CHECK(f.api->op_morphology(f.ctx, &opts, &f.exec) == AGES_GEOM_ERR_CANCELLED);
    f.exec.cancel = nullptr;
    printf("AGES-PASS geom morphology: dilate grows, contract shrinks, close bridges a gap\n");
}

struct Sdf {
    std::vector<float> values;
    ages_geom_sdf_opts opts{};

    Sdf(ages_geom_mesh mesh, uint32_t n, double lo, double hi, float band, uint32_t flags)
        : values((size_t)n * n * n, 1234.0f)
    {
        opts.size = sizeof(opts);
        opts.version = AGES_GEOM_SDF_OPTS_VERSION;
        opts.mesh = mesh;
        opts.values.data = values.data();
        opts.values.count = values.size();
        opts.values.stride = sizeof(float);
        opts.origin = {(float)lo, (float)lo, (float)lo};
        opts.cell_size = (float)((hi - lo) / (n - 1));
        opts.nx = opts.ny = opts.nz = n;
        opts.narrow_band = band;
        opts.flags = flags;
    }
};

// Compares against a sphere of radius 1 at the origin.
void check_sphere_sdf(const Sdf& sdf, double band)
{
    const double cell = sdf.opts.cell_size;
    size_t index = 0;
    for (uint32_t k = 0; k < sdf.opts.nz; ++k) {
        for (uint32_t j = 0; j < sdf.opts.ny; ++j) {
            for (uint32_t i = 0; i < sdf.opts.nx; ++i, ++index) {
                const double x = sdf.opts.origin.x + i * cell;
                const double y = sdf.opts.origin.y + j * cell;
                const double z = sdf.opts.origin.z + k * cell;
                const double exact = sqrt(x * x + y * y + z * z) - 1;
                const double got = sdf.values[index];
                // The tessellated sphere lies within 0.01 of the analytic one.
                if (fabs(exact) > 0.02) CHECK((got < 0) == (exact < 0));
                const double expected = exact > band ? band : exact < -band ? -band : exact;
                CHECK(fabs(got - expected) < 0.015);
            }
        }
    }
}

void test_sdf()
{
    Fixture f;
    const ages_geom_mesh sphere = f.sphere(FVector3d(0, 0, 0), 1, 48);
    for (const uint32_t flags : {0u, (uint32_t)AGES_GEOM_SDF_SIGN_WINDING}) {
        Sdf around(sphere, 24, -1.6, 1.6, 0, flags);
        CHECK(f.api->op_sdf(f.ctx, &around.opts, &f.exec) == AGES_OK);
        check_sphere_sdf(around, 3 * (double)around.opts.cell_size);

        // A band wider than the grid: every cell is exact.
        Sdf wide(sphere, 20, -1.5, 1.5, 10, flags);
        CHECK(f.api->op_sdf(f.ctx, &wide.opts, &f.exec) == AGES_OK);
        check_sphere_sdf(wide, 10);

        // Grids that cover part of the mesh, or none of it.
        Sdf corner(sphere, 17, 0.05, 1.65, 0, flags);
        CHECK(f.api->op_sdf(f.ctx, &corner.opts, &f.exec) == AGES_OK);
        check_sphere_sdf(corner, 3 * (double)corner.opts.cell_size);
        Sdf inside(sphere, 9, -0.2, 0.2, 0, flags);
        CHECK(f.api->op_sdf(f.ctx, &inside.opts, &f.exec) == AGES_OK);
        for (const float v : inside.values) CHECK(v == -3 * inside.opts.cell_size);
        Sdf far(sphere, 9, 100, 101, 0, flags);
        CHECK(f.api->op_sdf(f.ctx, &far.opts, &f.exec) == AGES_OK);
        for (const float v : far.values) CHECK(v == 3 * far.opts.cell_size);
        // Cells so small that the mesh is billions of cells away.
        Sdf tiny(sphere, 5, 100, 100.000001, 0, flags);
        tiny.opts.cell_size = 1e-9f;
        CHECK(f.api->op_sdf(f.ctx, &tiny.opts, &f.exec) == AGES_OK);
        for (const float v : tiny.values) CHECK(v == 3 * tiny.opts.cell_size);
    }

    Sdf empty(f.create(), 4, 0, 1, 0.5f, 0);
    CHECK(f.api->op_sdf(f.ctx, &empty.opts, &f.exec) == AGES_OK);
    for (const float v : empty.values) CHECK(v == 0.5f);

    Sdf bad(sphere, 8, -1, 1, 0, 0);
    bad.opts.values.count -= 1;
    CHECK(f.api->op_sdf(f.ctx, &bad.opts, &f.exec) == AGES_ERR_INVALID_ARG);
    bad.opts.values.count += 1;
    bad.opts.flags = 8;
    CHECK(f.api->op_sdf(f.ctx, &bad.opts, &f.exec) == AGES_ERR_INVALID_ARG);
    bad.opts.flags = 0;
    bad.opts.nx = bad.opts.ny = bad.opts.nz = 4096;
    CHECK(f.api->op_sdf(f.ctx, &bad.opts, &f.exec) == AGES_GEOM_ERR_TOO_LARGE);
    bad.opts.nx = bad.opts.ny = bad.opts.nz = 8;
    int32_t cancel = 1;
    f.exec.cancel = &cancel;
    CHECK(f.api->op_sdf(f.ctx, &bad.opts, &f.exec) == AGES_GEOM_ERR_CANCELLED);
    for (const float v : bad.values) CHECK(v == 1234.0f);
    f.exec.cancel = nullptr;
    printf("AGES-PASS geom sdf: sign and distance match a sphere, both sign modes\n");
}

// Every voxel op once; the hashes must not depend on threading.
std::vector<uint64_t> run_all(int threads)
{
    Fixture f(threads);
    std::vector<uint64_t> hashes;
    const ages_geom_mesh out = f.create();
    auto keep = [&]() { hashes.push_back(hash_mesh(f.mesh(out))); };

    SphereGrid grid(32, 2, 1.3);
    ages_geom_marching_cubes_opts marching = marching_opts(out, grid.grid);
    CHECK(f.api->op_marching_cubes(f.ctx, &marching, &f.exec) == AGES_OK);
    keep();

    const ages_geom_mesh boxes = two_boxes(f);
    ages_geom_solidify_opts solidify = solidify_opts(boxes, out);
    CHECK(f.api->op_solidify(f.ctx, &solidify, &f.exec) == AGES_OK);
    keep();

    // A fine mesh takes the flood fill through the AABB tree, a coarse box (long edges) the scatter path.
    const ages_geom_mesh inputs[2] = {f.sphere(FVector3d(0, 0, 0), 1, 48), f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1))};
    for (const ages_geom_mesh input : inputs) {
        morph(f, input, AGES_GEOM_MORPH_DILATE, 0.2, out);
        keep();
        morph(f, input, AGES_GEOM_MORPH_CLOSE, 0.2, out);
        keep();
    }

    for (const uint32_t flags : {0u, (uint32_t)AGES_GEOM_SDF_SIGN_WINDING}) {
        Sdf sdf(boxes, 32, -1.5, 2.5, 0, flags);
        CHECK(f.api->op_sdf(f.ctx, &sdf.opts, &f.exec) == AGES_OK);
        uint64_t h = 1469598103934665603ull;
        for (const float v : sdf.values) {
            uint32_t bits;
            memcpy(&bits, &v, sizeof(bits));
            h = (h ^ bits) * 1099511628211ull;
        }
        hashes.push_back(h);
    }
    return hashes;
}

void test_determinism()
{
    const std::vector<uint64_t> serial = run_all(0);
    CHECK(run_all(4) == serial);
    printf("AGES-PASS geom voxel: serial == parallel\n");
}

}  // namespace

int main()
{
    test_marching_cubes();
    test_solidify();
    test_morphology();
    test_sdf();
    test_determinism();
    return 0;
}
