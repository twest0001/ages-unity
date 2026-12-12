// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Hole filling, mostly smooth, on damaged and degenerate primitives.
// Every call must give a valid mesh or an error code, within two seconds a case.
//
//   ages_geom_fuzz_fill_holes [cases [first_case]]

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

const char* const kKinds[] = {"punched",   "damaged box", "cut cap",      "zero area",    "noisy",
                              "scaled",    "pinched",     "open sheet",   "shredded",     "random options"};

void remove_random(FDynamicMesh3& mesh, Random& random, int count)
{
    for (int i = 0; i < count; ++i) {
        const int tid = (int)(random.next() % mesh.MaxTriangleID());
        if (mesh.IsTriangle(tid)) mesh.RemoveTriangle(tid, true);
    }
}

// Removes the triangles around random vertices.
void punch(FDynamicMesh3& mesh, Random& random, int holes)
{
    for (int i = 0; i < holes; ++i) {
        const int vid = (int)(random.next() % mesh.MaxVertexID());
        if (!mesh.IsVertex(vid)) continue;
        TArray<int> triangles;
        for (int tid : mesh.VtxTrianglesItr(vid)) triangles.Add(tid);
        for (int tid : triangles) mesh.RemoveTriangle(tid, true);
    }
}

void remove_cap(FDynamicMesh3& mesh, double height)
{
    TArray<int> cap;
    for (int tid : mesh.TriangleIndicesItr()) {
        if (mesh.GetTriCentroid(tid).Z > height) cap.Add(tid);
    }
    for (int tid : cap) mesh.RemoveTriangle(tid, true);
}

// Moves some vertices onto a neighbour, leaving triangles with no area.
void collapse_vertices(FDynamicMesh3& mesh, Random& random, int rounds)
{
    for (int round = 0; round < rounds; ++round) {
        const int tid = (int)(random.next() % mesh.MaxTriangleID());
        if (!mesh.IsTriangle(tid)) continue;
        const FIndex3i t = mesh.GetTriangle(tid);
        mesh.SetVertex(t.A, mesh.GetVertex(t.B));
    }
}

void jitter(FDynamicMesh3& mesh, Random& random, double amount)
{
    for (int vid : mesh.VertexIndicesItr()) {
        const FVector3d d(random.uniform(-1, 1), random.uniform(-1, 1), random.uniform(-1, 1));
        mesh.SetVertex(vid, mesh.GetVertex(vid) + d * amount);
    }
}

struct Stats {
    int results = 0;
    int errors = 0;
    int64_t filled = 0, left = 0;
    double slowest = 0;
    int slowest_case = 0;
};

void run_case(Fixture& f, int index, Stats& stats)
{
    Random random(index + 1);
    const int kind = index % 10;
    const bool box = kind == 1 || kind == 7 || random.next() % 4 == 0;
    const ages_geom_mesh handle =
        box ? f.box(FVector3d(0, 0, 0), FVector3d(1, 1, 1), 2 + (int)(random.next() % 7))
            : f.sphere(FVector3d(0, 0, 0), 1, 5 + (int)(random.next() % 20));
    FDynamicMesh3& mesh = f.mesh(handle);

    switch (kind) {
        case 0: punch(mesh, random, 1 + (int)(random.next() % 5)); break;
        case 1: remove_random(mesh, random, 1 + (int)(random.next() % 12)); break;
        case 2: remove_cap(mesh, random.uniform(-0.8, 0.9)); break;
        case 3:
            collapse_vertices(mesh, random, 2 + (int)(random.next() % 20));
            punch(mesh, random, 1 + (int)(random.next() % 4));
            break;
        case 4:
            jitter(mesh, random, random.uniform(0.0, 0.4));
            punch(mesh, random, 1 + (int)(random.next() % 4));
            break;
        case 5: {
            remove_cap(mesh, random.uniform(-0.5, 0.8));
            const double scale = pow(10.0, (double)((int)(random.next() % 13) - 6));
            const FVector3d stretch(random.next() % 3 ? 1.0 : 1e-3, 1.0, random.next() % 3 ? 1.0 : 1e3);
            const double offset = random.next() % 3 ? 0.0 : 1e5;
            for (int vid : mesh.VertexIndicesItr()) {
                mesh.SetVertex(vid, mesh.GetVertex(vid) * stretch * scale + FVector3d(offset, offset, offset));
            }
            break;
        }
        case 6: {
            remove_cap(mesh, random.uniform(-0.3, 0.7));
            const int every = 1 + (int)(random.next() % 4);
            const FVector3d target(random.uniform(-1, 1), random.uniform(-1, 1), random.uniform(-1, 1));
            int n = 0;
            for (int vid : mesh.VertexIndicesItr()) {
                if (mesh.IsBoundaryVertex(vid) && (n++ % every) == 0) mesh.SetVertex(vid, target);
            }
            break;
        }
        case 7:
            // A sheet: what is left of a box, so the outline itself is a "hole".
            remove_cap(mesh, random.uniform(-1.0, -0.5));
            punch(mesh, random, (int)(random.next() % 3));
            break;
        case 8: remove_random(mesh, random, mesh.TriangleCount() / (1 + (int)(random.next() % 3))); break;
        default:
            punch(mesh, random, 1 + (int)(random.next() % 5));
            if (random.next() % 3 == 0) mesh.DiscardTriangleGroups();
            if (random.next() % 3 == 0) mesh.DiscardAttributes();
            break;
    }

    ages_geom_fill_holes_opts opts{};
    opts.size = sizeof(opts);
    opts.version = AGES_GEOM_FILL_HOLES_OPTS_VERSION;
    opts.mesh = handle;
    opts.method = AGES_GEOM_FILL_SMOOTH;
    opts.material_id = -1;
    opts.group = -1;
    if (kind == 9) {
        if (random.next() % 4 == 0) opts.method = (int32_t)(random.next() % 5);
        opts.material_id = (int32_t)(random.next() % 4) - 1;
        opts.group = (int32_t)(random.next() % 4) - 1;
        opts.flags = random.next() & 15u;
        if (random.next() % 3 == 0) opts.max_hole_edges = (int32_t)(random.next() % 20);
    }

    const uint64_t before = hash_mesh(mesh);
    const int open_before = boundary_edges(mesh);
    const ages_result r = f.api->op_fill_holes(f.ctx, &opts, &f.exec);
    bool ok = true;
    if (r < 0) {
        ++stats.errors;
        ok = hash_mesh(mesh) == before;
    } else {
        ++stats.results;
        stats.filled += f.report.counts[0];
        stats.left += f.report.counts[1];
        for (int vid : mesh.VertexIndicesItr()) {
            const FVector3d v = mesh.GetVertex(vid);
            ok = ok && isfinite(v.X) && isfinite(v.Y) && isfinite(v.Z);
        }
        ok = ok && valid(mesh);
        // Filling never opens anything, and with nothing left the mesh is closed.
        ok = ok && boundary_edges(mesh) <= open_before;
        ok = ok && (f.report.counts[1] != 0 || boundary_edges(mesh) == 0);
    }
    if (!ok) {
        fprintf(stderr, "case %d (%s): result %d, filled %lld left %lld, boundary %d -> %d\n", index, kKinds[kind], r,
                (long long)f.report.counts[0], (long long)f.report.counts[1], open_before, boundary_edges(mesh));
        CHECK(false);
    }
    CHECK(f.api->mesh_destroy(f.ctx, handle) == AGES_OK);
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
    printf("fill holes: %d results, %d error codes, %lld holes filled, %lld left; slowest %.3f s (case %d)\n",
           stats.results, stats.errors, (long long)stats.filled, (long long)stats.left, stats.slowest,
           stats.slowest_case);
    CHECK(slow == 0);
    CHECK(stats.results > cases / 2);
    printf("AGES-PASS geom fuzz_fill_holes: %d cases, 0 invalid meshes, 0 timeouts\n", cases);
    return 0;
}
