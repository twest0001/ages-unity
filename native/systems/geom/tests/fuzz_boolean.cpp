// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Booleans, self-union and plane cuts on randomly placed primitives and degenerate inputs.
// Every call must give a valid mesh or an error code, within two seconds a case.
//
//   ages_geom_fuzz_boolean [cases [first_case]]

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <atomic>
#include <chrono>
#include <thread>

#include "test_solid_util.hpp"

using namespace solidtest;

namespace {

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define AGES_FUZZ_SANITIZED 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__) || defined(AGES_FUZZ_SANITIZED)
constexpr int kDefaultCases = 1000;
#else
constexpr int kDefaultCases = 10000;
#endif
constexpr double kSecondsPerCase = 2.0;

const char* const kKinds[] = {"random",    "coplanar", "touching edge or face", "touching point", "nearly coplanar",
                              "zero area", "open",     "itself",                "extreme scale",  "random options"};

ages_quat random_rotation(Random& random)
{
    for (;;) {
        const double x = random.uniform(-1, 1), y = random.uniform(-1, 1);
        const double z = random.uniform(-1, 1), w = random.uniform(-1, 1);
        const double length = sqrt(x * x + y * y + z * z + w * w);
        if (length < 0.1 || length > 1) continue;
        return {(float)(x / length), (float)(y / length), (float)(z / length), (float)(w / length)};
    }
}

ages_transform identity()
{
    ages_transform t{};
    t.rot = {0, 0, 0, 1};
    t.scale = {1, 1, 1};
    return t;
}

ages_transform random_transform(Random& random)
{
    ages_transform t = identity();
    t.rot = random_rotation(random);
    t.pos = {(float)random.uniform(-1.2, 1.2), (float)random.uniform(-1.2, 1.2), (float)random.uniform(-1.2, 1.2)};
    t.scale = {(float)random.uniform(0.3, 1.5), (float)random.uniform(0.3, 1.5), (float)random.uniform(0.3, 1.5)};
    if (random.next() % 8 == 0) t.scale.x = -t.scale.x;  // mirrored placement
    return t;
}

// A unit box or sphere around the origin.
ages_geom_mesh primitive(Fixture& f, Random& random, bool box)
{
    if (box) return f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1), 2 + (int)(random.next() % 3));
    return f.sphere(FVector3d(0, 0, 0), 1, 6 + (int)(random.next() % 8));
}

// Moves some vertices onto a neighbour, leaving triangles with no area.
void collapse_vertices(FDynamicMesh3& mesh, Random& random)
{
    for (int round = 0; round < 3; ++round) {
        const int tid = (int)(random.next() % mesh.MaxTriangleID());
        if (!mesh.IsTriangle(tid)) continue;
        const FIndex3i t = mesh.GetTriangle(tid);
        mesh.SetVertex(t.A, mesh.GetVertex(t.B));
    }
}

void open_up(FDynamicMesh3& mesh, Random& random)
{
    const int remove = 1 + (int)(random.next() % 4);
    for (int i = 0; i < remove; ++i) {
        const int tid = (int)(random.next() % mesh.MaxTriangleID());
        if (mesh.IsTriangle(tid)) mesh.RemoveTriangle(tid, false);
    }
}

void scale_vertices(FDynamicMesh3& mesh, double scale)
{
    for (int vid : mesh.VertexIndicesItr()) mesh.SetVertex(vid, mesh.GetVertex(vid) * scale);
}

struct Stats {
    int results = 0;
    int errors = 0;
    int open_from_closed = 0;
    double slowest = 0;
    int slowest_case = 0;
};

void check_output(Fixture& f, ages_geom_mesh handle, int index, const char* what)
{
    const FDynamicMesh3& mesh = f.mesh(handle);
    bool finite = true;
    for (int vid : mesh.VertexIndicesItr()) {
        const FVector3d v = mesh.GetVertex(vid);
        finite = finite && isfinite(v.X) && isfinite(v.Y) && isfinite(v.Z);
    }
    if (!valid(mesh) || !finite) {
        fprintf(stderr, "case %d: %s gave an invalid mesh\n", index, what);
        CHECK(false);
    }
}

void run_case(Fixture& f, int index, Stats& stats)
{
    Random random(index + 1);
    const int kind = index % 10;
    const bool first_box = kind >= 1 && kind <= 4 ? true : random.next() % 2 == 0;
    const bool second_box = kind >= 1 && kind <= 4 ? true : random.next() % 2 == 0;
    const ages_geom_mesh a = primitive(f, random, first_box);
    const ages_geom_mesh b = kind == 7 ? a : primitive(f, random, second_box);
    const ages_geom_mesh out = f.create();

    ages_transform ta = random_transform(random);
    ages_transform tb = random_transform(random);
    bool closed = true;
    if (kind >= 1 && kind <= 4) {
        // Unit boxes on a half-unit lattice: faces, edges and corners meet exactly.
        ta = identity();
        tb = identity();
        auto step = [&random]() { return 0.5f * (float)((int)(random.next() % 9) - 4); };
        if (kind == 1) tb.pos = {step(), 0, random.next() % 2 ? step() : 0.0f};
        if (kind == 2) tb.pos = {2, random.next() % 2 ? 2.0f : step(), 0};
        if (kind == 3) tb.pos = {2, 2, random.next() % 2 ? 2.0f : -2.0f};
        if (kind == 4) {
            tb.pos = {step(), step(), 0};
            const float jitter = (float)pow(10.0, -(double)(3 + random.next() % 6));
            tb.pos.x += jitter;
            tb.pos.z += jitter * (float)random.uniform(-1, 1);
        }
        if (random.next() % 3 == 0) tb.scale = {0.5f, 0.5f, 0.5f};
    }
    if (kind == 5) {
        collapse_vertices(f.mesh(a), random);
        collapse_vertices(f.mesh(b), random);
    }
    if (kind == 6) {
        open_up(f.mesh(a), random);
        if (random.next() % 2) open_up(f.mesh(b), random);
        closed = false;
    }
    if (kind == 8) {
        const double scale = random.next() % 2 ? 1e-4 : 1e4;
        scale_vertices(f.mesh(a), scale);
        if (b.id != a.id) scale_vertices(f.mesh(b), scale);
        for (ages_transform* t : {&ta, &tb}) {
            t->pos = {t->pos.x * (float)scale, t->pos.y * (float)scale, t->pos.z * (float)scale};
        }
    }

    ages_geom_boolean_opts opts{};
    opts.size = sizeof(opts);
    opts.version = AGES_GEOM_BOOLEAN_OPTS_VERSION;
    opts.a = a;
    opts.b = b;
    opts.out = out;
    opts.transform_a = &ta;
    opts.transform_b = &tb;
    opts.operation = (int32_t)(random.next() % (AGES_GEOM_BOOL_NEW_GROUP_OUTSIDE + 1));
    if (kind == 9) {
        opts.flags = random.next() & 63u;
        opts.preserve_uvs_only_of = (int32_t)(random.next() % 3);
        if (random.next() % 4 == 0) opts.snap_tolerance = 1e-3;
        if (random.next() % 4 == 0) opts.simplify_angle_deg = 5;
    }
    const ages_result r = f.api->op_boolean(f.ctx, &opts, &f.exec);
    if (r < 0) {
        ++stats.errors;
    } else {
        ++stats.results;
        check_output(f, out, index, "boolean");
        if (closed && opts.operation <= AGES_GEOM_BOOL_INTERSECT && !(opts.flags & AGES_GEOM_BOOL_NO_WELD) &&
            boundary_edges(f.mesh(out)) != 0) {
            ++stats.open_from_closed;
        }
    }

    // The same inputs as one mesh, through self-union.
    if (index % 13 == 0 && b.id != a.id) {
        CHECK(f.api->mesh_append(f.ctx, a, b, &tb) == AGES_OK);
        ages_geom_self_union_opts merge{};
        merge.size = sizeof(merge);
        merge.version = AGES_GEOM_SELF_UNION_OPTS_VERSION;
        merge.mesh = a;
        merge.out = out;
        if (f.api->op_self_union(f.ctx, &merge, &f.exec) >= 0) check_output(f, out, index, "self-union");
    }
    // A cut through the inputs.
    if (index % 11 == 0) {
        const ages_geom_mesh other = f.create();
        ages_geom_plane_cut_opts cut{};
        cut.size = sizeof(cut);
        cut.version = AGES_GEOM_PLANE_CUT_OPTS_VERSION;
        cut.mesh = a;
        cut.other = other;
        const float scale = kind == 8 ? 0.0f : 1.0f;
        cut.plane_point = {scale * (float)(0.5 * ((int)(random.next() % 5) - 2)), 0, 0};
        const ages_quat q = random_rotation(random);
        const float length = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z);
        if (random.next() % 2 && length > 0.1f) {
            cut.plane_normal = {q.x / length, q.y / length, q.z / length};
        } else {
            cut.plane_normal = {1, 0, 0};
        }
        cut.cap = (int32_t)(random.next() % 4);
        cut.cap_material_id = -1;
        cut.cap_group = -1;
        if (f.api->op_plane_cut(f.ctx, &cut, &f.exec) >= 0) {
            check_output(f, a, index, "plane cut");
            check_output(f, other, index, "plane cut (other side)");
        }
        CHECK(f.api->mesh_destroy(f.ctx, other) == AGES_OK);
    }

    CHECK(f.api->mesh_destroy(f.ctx, a) == AGES_OK);
    if (b.id != a.id) CHECK(f.api->mesh_destroy(f.ctx, b) == AGES_OK);
    CHECK(f.api->mesh_destroy(f.ctx, out) == AGES_OK);
}

}  // namespace

int main(int argc, char** argv)
{
    const int cases = argc > 1 ? atoi(argv[1]) : kDefaultCases;
    const int first = argc > 2 ? atoi(argv[2]) : 0;

    // A call that never returns is a failure too.
    std::atomic<int> current{first};
    std::atomic<bool> done{false};
    std::thread watchdog([&]() {
        int seen = -1, ticks = 0;
        while (!done.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const int now = current.load();
            ticks = now == seen ? ticks + 1 : 0;
            seen = now;
            if (ticks > 600) {
                fprintf(stderr, "case %d (%s) hangs\n", now, kKinds[now % 10]);
                abort();
            }
        }
    });

    Stats stats;
    int slow = 0;
    {
        Fixture f;
        f.host.quiet = true;
        for (int index = first; index < first + cases; ++index) {
            current.store(index);
            const auto start = std::chrono::steady_clock::now();
            run_case(f, index, stats);
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            if (seconds > stats.slowest) {
                stats.slowest = seconds;
                stats.slowest_case = index;
            }
            if (seconds > kSecondsPerCase) {
                fprintf(stderr, "case %d (%s) took %.2f s\n", index, kKinds[index % 10], seconds);
                ++slow;
            }
        }
    }
    done.store(true);
    watchdog.join();
    printf("booleans: %d results, %d error codes, %d open results from closed inputs; slowest %.3f s (case %d)\n",
           stats.results, stats.errors, stats.open_from_closed, stats.slowest, stats.slowest_case);
    CHECK(slow == 0);
    CHECK(stats.results > cases / 2);
    printf("AGES-PASS geom fuzz_boolean: %d cases, 0 invalid meshes, 0 timeouts\n", cases);
    return 0;
}
