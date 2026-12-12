// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Booleans: volume identities on random primitive pairs; self-union.
#include "test_solid_util.hpp"

using namespace solidtest;

namespace {

ages_geom_boolean_opts boolean_opts(ages_geom_mesh a, ages_geom_mesh b, ages_geom_mesh out, int operation)
{
    ages_geom_boolean_opts opts{};
    opts.size = sizeof(opts);
    opts.version = AGES_GEOM_BOOLEAN_OPTS_VERSION;
    opts.a = a;
    opts.b = b;
    opts.out = out;
    opts.operation = operation;
    return opts;
}

ages_transform random_transform(Random& random)
{
    ages_transform t{};
    double q[4], length = 0;
    for (double& v : q) {
        v = random.uniform(-1, 1);
        length += v * v;
    }
    length = sqrt(length);
    t.rot = ages_quat{(float)(q[0] / length), (float)(q[1] / length), (float)(q[2] / length), (float)(q[3] / length)};
    t.pos = ages_vec3{(float)random.uniform(-0.7, 0.7), (float)random.uniform(-0.7, 0.7),
                      (float)random.uniform(-0.7, 0.7)};
    const float s = (float)random.uniform(0.6, 1.4);
    t.scale = ages_vec3{s, s, s};
    return t;
}

// The result's volume; checks that it is valid and closed.
double run(Fixture& f, const ages_geom_boolean_opts& opts)
{
    const ages_result result = f.api->op_boolean(f.ctx, &opts, &f.exec);
    if (result != AGES_OK || f.report.counts[0] != 0) {
        std::fprintf(stderr, "op %d: result %d, warnings %u, open edges %lld, tris a %d b %d\n", opts.operation, result,
                     f.report.warnings, (long long)f.report.counts[0], f.mesh(opts.a).TriangleCount(),
                     f.mesh(opts.b).TriangleCount());
    }
    CHECK(result == AGES_OK);
    CHECK(f.report.counts[0] == 0);
    const FDynamicMesh3& out = f.mesh(opts.out);
    CHECK(valid(out));
    CHECK(boundary_edges(out) == 0);
    return volume(out);
}

void test_identities()
{
    Fixture f;
    const ages_geom_mesh shapes[3] = {f.box(FVector3d(0, 0, 0), FVector3d(0.8, 0.6, 0.7), 3),
                                      f.sphere(FVector3d(0, 0, 0), 0.9, 12),
                                      f.box(FVector3d(0, 0, 0), FVector3d(1.1, 0.25, 0.25), 2)};
    const ages_geom_mesh out = f.create();
    Random random(11);
    double worst = 0;
    for (int i = 0; i < 100; ++i) {
        const ages_geom_mesh a = shapes[random.next() % 3];
        const ages_geom_mesh b = shapes[random.next() % 3];
        const ages_transform ta = random_transform(random);
        const ages_transform tb = random_transform(random);
        const double sa = ta.scale.x, sb = tb.scale.x;
        const double va = volume(f.mesh(a)) * sa * sa * sa;
        const double vb = volume(f.mesh(b)) * sb * sb * sb;

        double results[3];
        const int operations[3] = {AGES_GEOM_BOOL_UNION, AGES_GEOM_BOOL_INTERSECT, AGES_GEOM_BOOL_DIFFERENCE};
        for (int k = 0; k < 3; ++k) {
            ages_geom_boolean_opts opts = boolean_opts(a, b, out, operations[k]);
            opts.transform_a = &ta;
            opts.transform_b = &tb;
            results[k] = run(f, opts);
        }
        const double identity = fabs(results[0] + results[1] - va - vb) / (va + vb);
        const double difference = fabs(results[2] - (va - results[1])) / va;
        worst = FMath::Max(worst, FMath::Max(identity, difference));
        if (identity > 1e-3 || difference > 1e-3) {
            std::fprintf(stderr, "pair %d: u=%g i=%g d=%g a=%g b=%g\n", i, results[0], results[1], results[2], va, vb);
            CHECK(false);
        }
    }
    std::printf("AGES-PASS geom boolean: 100 pairs, |A+B|+|A&B| = |A|+|B|, worst %.2g relative\n", worst);
}

void test_self_and_flags()
{
    Fixture f;
    const ages_geom_mesh a = f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1), 3);
    const ages_geom_mesh b = f.box(FVector3d(1, 1, 1), FVector3d(1, 1, 1), 2);
    const ages_geom_mesh sphere = f.sphere(FVector3d(0, 0, 0), 1.0, 14);
    const ages_geom_mesh out = f.create();
    const double va = volume(f.mesh(a));

    // A - A is empty, A + A and A & A are A.
    for (const ages_geom_mesh m : {a, sphere}) {
        const double v = volume(f.mesh(m));
        CHECK(fabs(run(f, boolean_opts(m, m, out, AGES_GEOM_BOOL_DIFFERENCE))) < 1e-9);
        CHECK(near(run(f, boolean_opts(m, m, out, AGES_GEOM_BOOL_UNION)), v, 1e-6));
        CHECK(near(run(f, boolean_opts(m, m, out, AGES_GEOM_BOOL_INTERSECT)), v, 1e-6));
    }

    // The output may be an input. Boxes overlap in a unit cube.
    const ages_geom_mesh copy = f.create();
    f.mesh(copy) = f.mesh(a);
    CHECK(near(run(f, boolean_opts(copy, b, copy, AGES_GEOM_BOOL_UNION)), 8 + 8 - 1, 1e-6));
    CHECK(f.mesh(copy).HasAttributes() && f.mesh(copy).HasTriangleGroups());

    // Faces that coincide.
    const ages_geom_mesh touching = f.box(FVector3d(2, 0, 0), FVector3d(1, 1, 1), 2);
    CHECK(near(run(f, boolean_opts(a, touching, out, AGES_GEOM_BOOL_UNION)), 16, 1e-6));
    CHECK(near(run(f, boolean_opts(a, touching, out, AGES_GEOM_BOOL_DIFFERENCE)), 8, 1e-6));

    // Simplification keeps the volume.
    ages_geom_boolean_opts opts = boolean_opts(a, b, out, AGES_GEOM_BOOL_DIFFERENCE);
    opts.flags = AGES_GEOM_BOOL_SIMPLIFY_NEW_EDGES;
    CHECK(near(run(f, opts), 7, 1e-6));

    // Trim leaves the cut open and says so.
    opts = boolean_opts(a, b, out, AGES_GEOM_BOOL_TRIM_INSIDE);
    CHECK(f.api->op_boolean(f.ctx, &opts, &f.exec) == AGES_GEOM_PARTIAL);
    CHECK(f.report.warnings == AGES_GEOM_WARN_OPEN_RESULT && f.report.counts[0] > 0 && valid(f.mesh(out)));

    // New group keeps the surface and tags the inside part.
    opts = boolean_opts(a, b, out, AGES_GEOM_BOOL_NEW_GROUP_INSIDE);
    CHECK(f.api->op_boolean(f.ctx, &opts, &f.exec) == AGES_OK);
    CHECK(near(volume(f.mesh(out)), va, 1e-6) && valid(f.mesh(out)) && boundary_edges(f.mesh(out)) == 0);

    // No weld: the two pieces stay apart along the cut.
    opts = boolean_opts(a, b, out, AGES_GEOM_BOOL_UNION);
    opts.flags = AGES_GEOM_BOOL_NO_WELD;
    CHECK(f.api->op_boolean(f.ctx, &opts, &f.exec) == AGES_GEOM_PARTIAL);
    CHECK(f.report.counts[0] > 0 && valid(f.mesh(out)));

    // Empty operands.
    const ages_geom_mesh empty = f.create();
    CHECK(near(run(f, boolean_opts(a, empty, out, AGES_GEOM_BOOL_UNION)), va, 1e-9));
    CHECK(near(run(f, boolean_opts(a, empty, out, AGES_GEOM_BOOL_DIFFERENCE)), va, 1e-9));
    CHECK(run(f, boolean_opts(a, empty, out, AGES_GEOM_BOOL_INTERSECT)) == 0);
    CHECK(near(run(f, boolean_opts(empty, b, out, AGES_GEOM_BOOL_UNION)), 8, 1e-9));
    CHECK(run(f, boolean_opts(empty, empty, out, AGES_GEOM_BOOL_UNION)) == 0);

    // Invalid options change nothing.
    const uint64_t before = hash_mesh(f.mesh(copy));
    opts = boolean_opts(a, b, copy, 7);
    CHECK(f.api->op_boolean(f.ctx, &opts, nullptr) == AGES_ERR_INVALID_ARG);
    opts = boolean_opts(a, ages_geom_mesh{999}, copy, AGES_GEOM_BOOL_UNION);
    CHECK(f.api->op_boolean(f.ctx, &opts, nullptr) == AGES_ERR_INVALID_HANDLE);
    ages_transform flat{};
    flat.rot.w = 1;
    opts = boolean_opts(a, b, copy, AGES_GEOM_BOOL_UNION);
    opts.transform_a = &flat;
    CHECK(f.api->op_boolean(f.ctx, &opts, nullptr) == AGES_ERR_INVALID_ARG);
    int32_t cancel = 1;
    ages_geom_exec cancelled = f.exec;
    cancelled.cancel = &cancel;
    opts = boolean_opts(a, b, copy, AGES_GEOM_BOOL_UNION);
    CHECK(f.api->op_boolean(f.ctx, &opts, &cancelled) == AGES_GEOM_ERR_CANCELLED);
    CHECK(hash_mesh(f.mesh(copy)) == before);
    std::printf("AGES-PASS geom boolean: identities with self, coplanar faces, flags, empty and invalid input\n");
}

void test_self_union()
{
    Fixture f;
    const ages_geom_mesh a = f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1), 3);
    const ages_geom_mesh b = f.box(FVector3d(1, 1, 1), FVector3d(1, 1, 1), 2);
    {
        FDynamicMeshEditor editor(&f.mesh(a));
        FMeshIndexMappings mappings;
        editor.AppendMesh(&f.mesh(b), mappings);
    }
    const ages_geom_mesh out = f.create();
    ages_geom_self_union_opts opts{};
    opts.size = sizeof(opts);
    opts.version = AGES_GEOM_SELF_UNION_OPTS_VERSION;
    opts.mesh = a;
    opts.out = out;
    CHECK(f.api->op_self_union(f.ctx, &opts, &f.exec) == AGES_OK);
    CHECK(valid(f.mesh(out)) && boundary_edges(f.mesh(out)) == 0);
    CHECK(near(volume(f.mesh(out)), 15, 1e-6));
    // In place.
    opts.out = ages_geom_mesh{0};
    CHECK(f.api->op_self_union(f.ctx, &opts, &f.exec) == AGES_OK);
    CHECK(near(volume(f.mesh(a)), 15, 1e-6));
    std::printf("AGES-PASS geom self-union: two overlapping boxes, volume 15\n");
}

void test_parallel()
{
    uint64_t hashes[2][4];
    for (int run_index = 0; run_index < 2; ++run_index) {
        Fixture f(run_index == 0 ? 0 : 4);
        const ages_geom_mesh a = f.sphere(FVector3d(0, 0, 0), 1.0, 60);
        const ages_geom_mesh b = f.sphere(FVector3d(0.7, 0.3, 0.2), 0.8, 60);
        const ages_geom_mesh out = f.create();
        for (int op = 0; op < 3; ++op) {
            run(f, boolean_opts(a, b, out, op));
            hashes[run_index][op] = hash_mesh(f.mesh(out));
        }
        CHECK(f.api->mesh_append(f.ctx, a, b, nullptr) == AGES_OK);
        ages_geom_self_union_opts merge{};
        merge.size = sizeof(merge);
        merge.version = AGES_GEOM_SELF_UNION_OPTS_VERSION;
        merge.mesh = a;
        merge.out = out;
        CHECK(f.api->op_self_union(f.ctx, &merge, &f.exec) >= 0);
        hashes[run_index][3] = hash_mesh(f.mesh(out));
        if (run_index == 1) CHECK(f.host.parallel_calls.load() > 0);
    }
    for (int op = 0; op < 4; ++op) CHECK(hashes[0][op] == hashes[1][op]);
    std::printf("AGES-PASS geom boolean: serial == parallel\n");
}

}  // namespace

int main()
{
    test_identities();
    test_self_and_flags();
    test_self_union();
    test_parallel();
    return 0;
}
