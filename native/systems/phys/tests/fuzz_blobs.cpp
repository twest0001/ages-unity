// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Mutated blobs: truncations, bit flips and huge counts. Without a matching hash
// every one is refused; with the hash recomputed the structural checks refuse it or
// the geometry that comes back is safe to use (run under ASan to prove it).
//
// AGES_PHYS_FUZZ_CASES sets the mutations per blob kind (default 100000).

#include <string.h>

#include "core_common.hpp"
#include "epic/core/cook/cook.hpp"
#include "tests/test_support.hpp"

using namespace ages::phys;
using test::at;
using test::Rng;

namespace {

TestHost g_host;
ages::Host host() { return ages::Host(&g_host.api); }

constexpr int kBases = 4;
constexpr uint32_t kHeader = 32;

struct Base {
    uint8_t* data;
    uint64_t size;
};
Base g_base[3][kBases];

void keep(Base& b, const ages::Array<uint8_t>& blob)
{
    b.size = blob.size();
    b.data = static_cast<uint8_t*>(malloc(b.size));
    memcpy(b.data, blob.data(), b.size);
}

void make_bases()
{
    Rng rng;
    for (int i = 0; i < kBases; ++i) {
        ages::Array<uint8_t> blob(host());
        Vec3f points[40];
        const uint32_t n = 4 + 12 * i;
        for (uint32_t k = 0; k < n; ++k) {
            const Vec3 d = rng.direction();
            points[k] = Vec3f(d * rng.range(20, 50));
        }
        ConvexCookInput convex = {points, n, i & 1 ? 1.0 : -1.0, 0};
        EXPECT(cook_convex(&g_host.api, convex, blob) == AGES_OK, "base hull");
        keep(g_base[0][i], blob);

        const uint32_t side = 2 + i * 2;
        Vec3f grid[64];
        uint32_t indices[7 * 7 * 6];
        uint16_t materials[7 * 7 * 2];
        for (uint32_t y = 0; y < side; ++y) {
            for (uint32_t x = 0; x < side; ++x) {
                grid[y * side + x] = Vec3f(Vec3(30.0 * x, 30.0 * y, rng.range(-10, 10)));
            }
        }
        uint32_t m = 0;
        for (uint32_t y = 0; y + 1 < side; ++y) {
            for (uint32_t x = 0; x + 1 < side; ++x) {
                const uint32_t p = y * side + x, quad[6] = {p, p + 1, p + side + 1, p, p + side + 1, p + side};
                for (uint32_t k = 0; k < 6; ++k) indices[m++] = quad[k];
            }
        }
        for (uint32_t k = 0; k < m / 3; ++k) materials[k] = uint16_t(k);
        MeshCookInput mesh = {grid, side * side, indices, m, (i & 1) ? materials : nullptr, 0};
        EXPECT(cook_mesh(&g_host.api, mesh, blob) == AGES_OK, "base mesh");
        keep(g_base[1][i], blob);

        float heights[100];
        uint8_t cells[81];
        const uint32_t rows = 2 + i * 2, cols = 3 + i * 2;
        for (uint32_t k = 0; k < rows * cols; ++k) heights[k] = float(rng.range(-10, 10));
        for (uint32_t k = 0; k < (rows - 1) * (cols - 1); ++k) cells[k] = uint8_t(k % 7 == 3 ? 255 : k % 3);
        HeightFieldCookInput field = {rows, cols, heights, (i & 1) ? cells : nullptr, 30, 30,
                                      Vec3(0, 1, 0), Vec3(1, 0, 0), Vec3(0, 0, 1), 0};   // AGES-AXIS-OK: test basis
        EXPECT(cook_heightfield(&g_host.api, field, blob) == AGES_OK, "base field");
        keep(g_base[2][i], blob);
    }
}

void fix_hash(uint8_t* data, uint64_t size)
{
    if (size < kHeader) return;
    const uint64_t payload = size - kHeader;
    uint64_t h = 0xcbf29ce484222325ULL;
    for (uint64_t i = kHeader; i < size; ++i) h = (h ^ data[i]) * 0x100000001b3ULL;
    memcpy(data + 16, &payload, 8);
    memcpy(data + 24, &h, 8);
}

// Everything the library does with a registered shape.
void use(Rng& rng, const GeometryView& view)
{
    uint32_t np = 0, ni = 0;
    EXPECT(geometry_triangles(view, nullptr, nullptr, &np, &ni) == AGES_OK, "triangle counts");
    EXPECT(np < 100000 && ni < 1000000, "%u points, %u indices", np, ni);
    Vec3f* points = static_cast<Vec3f*>(malloc(sizeof(Vec3f) * (np + 1)));
    uint32_t* indices = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * (ni + 1)));
    geometry_triangles(view, points, indices, &np, &ni);
    for (uint32_t i = 0; i < ni; ++i) EXPECT(indices[i] < np, "index %u of %u", indices[i], np);
    free(points);
    free(indices);

    GeomRef g = {};
    g.type = view.type;
    g.flags = view.geom_flags;
    g.data = view.data;
    g.margin = view.margin;
    g.scale = Vec3(1, 1, 1);
    if (rng.below(4) == 0) {
        g.scale = Vec3(-1.5, 0.5, 2);
        g.flags |= kGeomFlagScaled;
    }
    geom_bounds(g);
    // Aim at one of the shape's own points so the narrow code runs.
    const Vec3 target = view.bounds.center();
    const Vec3 half = view.bounds.extents() * 0.5;
    const Real u = rng.range(-1, 1), v = rng.range(-1, 1), w = rng.range(-1, 1);
    const Vec3 on = target + Vec3(half.x * u, half.y * v, half.z * w);
    const Vec3 start = on + rng.direction() * 200;
    const Vec3 dir = (on - start).get_safe_normal(0);
    RayHit ray;
    geom_raycast(g, start, dir, 500, rng.below(2) ? 2.0 : 0.0, ray);
    const GeomRef probe = rng.below(2) ? test::sphere(10) : test::box(Vec3(8, 8, 8));
    MTDInfo mtd;
    geom_overlap(g, at(Vec3()), probe, at(on), 0, &mtd);
    SweepHit sweep;
    geom_sweep(g, at(Vec3()), probe, at(start), dir, 500, 0, true, sweep);
    geom_face_material_index(g, ray.face_index);

    alignas(16) static uint8_t scratch_memory[1 << 16];
    ContactScratch* scratch = contact_scratch_init(scratch_memory, sizeof scratch_memory);
    ContactPointf contacts[kMaxMeshManifoldPoints];
    ManifoldSink sink = {contacts, kMaxMeshManifoldPoints, 0};
    ManifoldSettings settings = {2, 0, kManifoldSmoothEdges | kManifoldCullBackFaces, 0};
    generate_manifold(g, at(Vec3()), probe, at(on + Vec3(0, 0, rng.range(-12, 12))), settings, nullptr, scratch,
                      sink);
}

}  // namespace

int main()
{
    const char* env = getenv("AGES_PHYS_FUZZ_CASES");
    const int cases = env ? atoi(env) : 100000;
    make_bases();
    Rng rng;
    const char* const names[3] = {"convex", "mesh", "heightfield"};
    for (int kind = 0; kind < 3; ++kind) {
        // Unmutated blobs open and are used.
        for (int i = 0; i < kBases; ++i) {
            GeometryView view;
            uint8_t* copy = static_cast<uint8_t*>(malloc(g_base[kind][i].size));
            memcpy(copy, g_base[kind][i].data, g_base[kind][i].size);
            EXPECT(geometry_blob_open(&g_host.api, copy, g_base[kind][i].size, view) == AGES_OK, "%s base", names[kind]);
            for (int k = 0; k < 50; ++k) use(rng, view);
            free(copy);
        }
        long refused = 0, versions = 0, accepted = 0;
        for (int n = 0; n < cases; ++n) {
            const Base& base = g_base[kind][rng.below(kBases)];
            uint64_t size = base.size;
            const uint32_t what = rng.below(8);
            if (what == 0) size = rng.below(uint32_t(base.size));                     // truncated anywhere
            if (what == 1) size = kHeader + 16 * rng.below(uint32_t((base.size - kHeader) / 16));
            // An exactly sized buffer, so that reading past it is visible to ASan.
            uint8_t* copy = static_cast<uint8_t*>(malloc(size ? size : 1));
            memcpy(copy, base.data, size);
            if (what >= 2 && what <= 4) {                                             // bit flips
                const uint32_t flips = 1 + rng.below(8);
                for (uint32_t f = 0; f < flips; ++f) {
                    // Half of them in the headers, where the counts and offsets are.
                    const uint32_t limit = rng.below(2) && size > 320 ? 320 : uint32_t(size);
                    copy[rng.below(limit)] ^= uint8_t(1u << rng.below(8));
                }
            } else if (what >= 5) {                                                   // huge or odd counts
                const uint32_t values[8] = {0xffffffffu, 0x7fffffffu, 0x80000000u, 0x10000u, 0, 1, 255, rng.next()};
                const uint32_t writes = 1 + rng.below(3);
                for (uint32_t w = 0; w < writes; ++w) {
                    const uint32_t limit = rng.below(2) && size > 320 ? 320 : uint32_t(size);
                    const uint32_t at_word = 4 * rng.below(limit / 4);
                    const uint32_t v = values[rng.below(8)];
                    memcpy(copy + at_word, &v, 4);
                }
            }
            const bool rehash = (n & 1) != 0;
            if (rehash) fix_hash(copy, size);
            const bool same = size == base.size && memcmp(copy, base.data, size) == 0;
            GeometryView view;
            const ages_result r = geometry_blob_open(&g_host.api, copy, size, view);
            if (r == AGES_OK) {
                ++accepted;
                EXPECT(rehash || same, "%s %d: a changed blob passed its hash", names[kind], n);
                use(rng, view);
            } else {
                // The version field is not hashed: a change there reads as another cook.
                EXPECT(r == AGES_ERR_CORRUPT_DATA || r == AGES_ERR_VERSION, "%s %d: result %d", names[kind], n, int(r));
                if (r == AGES_ERR_VERSION) {
                    ++versions;
                    uint32_t version, original;
                    memcpy(&version, copy + 8, 4);
                    memcpy(&original, base.data + 8, 4);
                    EXPECT(version != original, "%s %d: version error without a version change", names[kind], n);
                } else {
                    ++refused;
                }
            }
            free(copy);
        }
        printf("%s: %d mutations, %ld corrupt, %ld other version, %ld valid\n", names[kind], cases, refused, versions,
               accepted);
    }
    for (auto& kind : g_base) {
        for (Base& b : kind) free(b.data);
    }
    EXPECT(g_host.live == 0, "%ld allocations leaked", g_host.live);
    return test::finish("ages_phys_fuzz_blobs");
}
