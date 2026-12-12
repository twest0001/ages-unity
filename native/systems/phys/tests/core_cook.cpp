// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cook tests: hulls of random clouds, mesh BVH coverage, height-field facing,
// byte determinism. The "cook hash" line must be the same on every compiler.

#include <string.h>

#include "core_common.hpp"
#include "epic/core/convex/convex_data.hpp"
#include "epic/core/cook/cook.hpp"
#include "epic/core/mesh/triangle_source.hpp"
#include "tests/test_support.hpp"

using namespace ages::phys;
using test::Rng;

namespace {

uint64_t g_hash = 0xcbf29ce484222325ULL;
void fold(uint64_t v) { g_hash = (g_hash ^ v) * 0x100000001b3ULL; }

TestHost g_host;
ages::Host host() { return ages::Host(&g_host.api); }

bool same_bytes(const ages::Array<uint8_t>& a, const ages::Array<uint8_t>& b)
{
    return a.size() == b.size() && memcmp(a.data(), b.data(), a.size()) == 0;
}

void cloud(Rng& rng, Vec3f* points, uint32_t count)
{
    const Vec3 half = rng.vec(5, 200);
    const Vec3 centre = rng.vec(-100, 100);
    const uint32_t shape = rng.below(3);
    for (uint32_t i = 0; i < count; ++i) {
        Vec3 p = shape == 0 ? rng.vec(-1, 1) : rng.direction();
        if (shape == 2) p = p * rng.range(0.5, 1);
        points[i] = Vec3f(centre + Vec3(p.x * half.x, p.y * half.y, p.z * half.z));
    }
}

// Largest signed distance of p outside any face.
Real outside(const ConvexData& c, const Vec3& p)
{
    Real worst = -1e300;
    for (uint32_t f = 0; f < c.face_count; ++f) {
        const Real d = Vec3::dot(Vec3(c.planes()[f].n), p) - Real(c.planes()[f].d);
        if (d > worst) worst = d;
    }
    return worst;
}

void check_hull(const GeometryView& view, const Vec3f* points, uint32_t count, Real tolerance, int run)
{
    const ConvexData& c = *static_cast<const ConvexData*>(view.data);
    EXPECT(c.vertex_count <= 255, "run %d: %u vertices", run, c.vertex_count);
    for (uint32_t i = 0; i < c.vertex_count; ++i) {
        const Real d = outside(c, Vec3(c.vertices()[i]));
        EXPECT(d <= 1e-2, "run %d: vertex %u is %g outside a face", run, i, d);
    }
    for (uint32_t i = 0; tolerance >= 0 && i < count; ++i) {
        const Real d = outside(c, Vec3(points[i]));
        EXPECT(d <= tolerance, "run %d: input point %u is %g outside (tolerance %g)", run, i, d, tolerance);
    }
    // A closed polyhedron: V - E + F = 2.
    const int32_t euler = int32_t(c.vertex_count) - int32_t(c.face_index_count / 2) + int32_t(c.face_count);
    EXPECT(c.face_index_count % 2 == 0 && euler == 2, "run %d: V %u, E %u/2, F %u", run, c.vertex_count,
           c.face_index_count, c.face_count);

    // The triangles of the faces are wound outwards and enclose the stored volume (that
    // of the unmerged hull, so merged faces may differ by the merge distance).
    uint32_t np = 0, ni = 0;
    geometry_triangles(view, nullptr, nullptr, &np, &ni);
    static Vec3f verts[256];
    static uint32_t indices[8192];
    EXPECT(np <= 256 && ni <= 8192, "run %d: %u points, %u indices", run, np, ni);
    if (np > 256 || ni > 8192) return;
    geometry_triangles(view, verts, indices, &np, &ni);
    const Vec3 r = c.center_of_mass;
    Real volume = 0, area = 0;
    for (uint32_t i = 0; i < ni; i += 3) {
        const Vec3 a = Vec3(verts[indices[i]]) - r, b = Vec3(verts[indices[i + 1]]) - r,
                   d = Vec3(verts[indices[i + 2]]) - r;
        const Real v = Vec3::dot(a, Vec3::cross(b, d)) / 6;
        // A merged face need not be planar: its fan may dip in by the merge distance.
        const Real slack = (tolerance < 0 || tolerance > 0.5 ? Vec3::cross(b - a, d - a).size() / 6 : 0) + 1e-3;
        EXPECT(v >= -slack, "run %d: inward triangle, volume %g", run, v);
        volume += v;
        area += Vec3::cross(b - a, d - a).size() / 2;
    }
    const Real merged = tolerance < 0 || tolerance > 0.5 ? area : 0;
    EXPECT(fabs(volume - c.volume) <= 1e-3 * c.volume + merged, "run %d: volume %g, stored %g", run, volume, c.volume);
}

void test_hulls()
{
    Rng rng;
    static Vec3f points[4096];
    for (int run = 0; run < 1000; ++run) {
        const uint32_t count = 4 + rng.below(run % 10 == 0 ? 8 : 120);
        cloud(rng, points, count);
        const bool exact = (run & 1) != 0;
        ConvexCookInput in = {points, count, -1, exact ? 2u : 0u};
        ages::Array<uint8_t> blob(host()), again(host());
        const ages_result r = cook_convex(&g_host.api, in, blob);
        EXPECT(r == AGES_OK, "run %d: cook %d (%u points)", run, int(r), count);
        if (r != AGES_OK) continue;
        EXPECT(cook_convex(&g_host.api, in, again) == AGES_OK && same_bytes(blob, again), "run %d: bytes differ", run);
        GeometryView view;
        const ages_result o = geometry_blob_open(&g_host.api, blob.data(), blob.size(), view);
        EXPECT(o == AGES_OK && view.type == GeomType::Convex, "run %d: open %d", run, int(o));
        if (o != AGES_OK) continue;
        // Vertices closer than the merge distance (1 cm, or 1e-3 exact) are welded.
        check_hull(view, points, count, exact ? 1e-2 : 1.01, run);
        fold(view.content_hash);
    }

    // Far more extreme points than a hull may keep.
    for (uint32_t i = 0; i < 4096; ++i) points[i] = Vec3f(rng.direction() * 200.0);
    ConvexCookInput in = {points, 4096, -1, 0};
    ages::Array<uint8_t> blob(host());
    GeometryView view;
    EXPECT(cook_convex(&g_host.api, in, blob) == AGES_OK, "sphere cloud");
    EXPECT(geometry_blob_open(&g_host.api, blob.data(), blob.size(), view) == AGES_OK, "sphere cloud open");
    if (view.data) {
        check_hull(view, points, 4096, -1, -1);
        EXPECT(view.vertex_count >= 200, "sphere cloud kept only %u vertices", view.vertex_count);
        fold(view.content_hash);
    }

    // A box, its edge and face midpoints: 8 vertices and 6 faces.
    uint32_t n = 0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            for (int z = -1; z <= 1; ++z) points[n++] = Vec3f(Vec3(x * 50.0, y * 40.0, z * 30.0));
        }
    }
    ConvexCookInput box_in = {points, n, 2.0, 0};
    EXPECT(cook_convex(&g_host.api, box_in, blob) == AGES_OK, "box cook");
    EXPECT(geometry_blob_open(&g_host.api, blob.data(), blob.size(), view) == AGES_OK, "box open");
    if (view.data) {
        EXPECT(view.vertex_count == 8 && view.face_count == 6, "box: %u vertices, %u faces", view.vertex_count,
               view.face_count);
        EXPECT(view.margin == 2.0, "box margin %g", view.margin);
        EXPECT(fabs(view.mass.volume - 480000) < 1e-3, "box volume %g", view.mass.volume);
        EXPECT(view.mass.center_of_mass.size() < 1e-4, "box centre");
        fold(view.content_hash);
    }

    // A 20 m box: unit-density inertia near 1e17 cm^5 must still validate.
    n = 0;
    for (int x = -1; x <= 1; x += 2) {
        for (int y = -1; y <= 1; y += 2) {
            for (int z = -1; z <= 1; z += 2) points[n++] = Vec3f(Vec3(x * 1000.0, y * 1000.0, z * 1000.0));
        }
    }
    ConvexCookInput big_in = {points, n, -1, 0};
    EXPECT(cook_convex(&g_host.api, big_in, blob) == AGES_OK, "20 m box cook");
    EXPECT(geometry_blob_open(&g_host.api, blob.data(), blob.size(), view) == AGES_OK, "20 m box opens");

    // Degenerate input: collinear, coincident, too few.
    for (uint32_t i = 0; i < 32; ++i) points[i] = Vec3f(Vec3(i * 3.0, i * 6.0, i * 9.0));
    ConvexCookInput line = {points, 32, -1, 0};
    EXPECT(cook_convex(&g_host.api, line, blob) == AGES_ERR_INVALID_ARG, "collinear points cooked");
    for (uint32_t i = 0; i < 32; ++i) points[i] = Vec3f(Vec3(1, 2, 3));
    EXPECT(cook_convex(&g_host.api, line, blob) == AGES_ERR_INVALID_ARG, "coincident points cooked");
    line.count = 3;
    EXPECT(cook_convex(&g_host.api, line, blob) == AGES_ERR_INVALID_ARG, "3 points cooked");
    // A flat cloud becomes a thin prism.
    for (uint32_t i = 0; i < 64; ++i) {
        const Real x = rng.range(-100, 100), y = rng.range(-100, 100);
        points[i] = Vec3f(Vec3(x, y, 0));
    }
    ConvexCookInput flat = {points, 64, -1, 0};
    const ages_result r = cook_convex(&g_host.api, flat, blob);
    EXPECT(r == AGES_OK || r == AGES_ERR_INVALID_ARG, "flat cloud: %d", int(r));
    if (r == AGES_OK) {
        EXPECT(geometry_blob_open(&g_host.api, blob.data(), blob.size(), view) == AGES_OK, "flat open");
        if (view.data) check_hull(view, points, 64, 1.01, -2);
        fold(view.content_hash);
    }
}

struct Find {
    int32_t face;
    bool found;
};
bool find_face(void* user, int32_t face)
{
    Find& f = *static_cast<Find*>(user);
    if (face == f.face) f.found = true;
    return !f.found;
}

void test_mesh(uint32_t side, bool soup, uint32_t flags)
{
    Rng rng;
    const uint32_t point_count = side * side, tri_count = (side - 1) * (side - 1) * 2;
    ages::Array<Vec3f> points(host());
    ages::Array<uint32_t> indices(host());
    ages::Array<uint16_t> materials(host());
    EXPECT(points.resize(point_count) && indices.resize(tri_count * 3) && materials.resize(tri_count), "alloc");
    for (uint32_t y = 0; y < side; ++y) {
        for (uint32_t x = 0; x < side; ++x) {
            points[y * side + x] =
                soup ? Vec3f(rng.vec(-500, 500)) : Vec3f(Vec3(x * 20.0, y * 20.0, rng.range(-30, 30)));
        }
    }
    uint32_t n = 0;
    for (uint32_t y = 0; y + 1 < side; ++y) {
        for (uint32_t x = 0; x + 1 < side; ++x) {
            const uint32_t p = y * side + x;
            const uint32_t quad[6] = {p, p + 1, p + side + 1, p, p + side + 1, p + side};
            for (uint32_t i = 0; i < 6; ++i) indices[n++] = quad[i];
        }
    }
    for (uint32_t t = 0; t < tri_count; ++t) materials[t] = uint16_t(t % 7);
    MeshCookInput in = {points.data(), point_count, indices.data(), n, materials.data(), flags};
    ages::Array<uint8_t> blob(host()), again(host());
    const ages_result r = cook_mesh(&g_host.api, in, blob);
    EXPECT(r == AGES_OK, "mesh cook %d", int(r));
    if (r != AGES_OK) return;
    EXPECT(cook_mesh(&g_host.api, in, again) == AGES_OK && same_bytes(blob, again), "mesh bytes differ");
    GeometryView view;
    EXPECT(geometry_blob_open(&g_host.api, blob.data(), blob.size(), view) == AGES_OK, "mesh open");
    if (!view.data) return;
    fold(view.content_hash);
    EXPECT(view.face_count == tri_count && view.vertex_count == point_count, "mesh counts");

    GeomRef g = {};
    g.type = GeomType::TriangleMesh;
    g.data = view.data;
    g.scale = Vec3(1, 1, 1);
    core::TriangleSource source;
    EXPECT(core::make_triangle_source(g, source), "source");
    const bool flip = (flags & 1) != 0;
    for (uint32_t t = 0; t < tri_count; ++t) {
        core::Triangle tri;
        EXPECT(source.triangle(int32_t(t), tri), "triangle %u", t);
        const uint32_t order[3] = {0, flip ? 2u : 1u, flip ? 1u : 2u};
        AABB3 box = AABB3::empty_aabb();
        for (uint32_t i = 0; i < 3; ++i) {
            const Vec3 expected(points[indices[t * 3 + order[i]]]);
            EXPECT((tri.v[i] - expected).size() == 0, "triangle %u corner %u", t, i);
            box.grow_to_include(expected);
        }
        Find find = {int32_t(t), false};
        source.overlap(box, &find, find_face);
        EXPECT(find.found, "BVH misses triangle %u", t);
        EXPECT(geom_face_material_index(g, int32_t(t)) == int32_t(t % 7), "material of %u", t);
    }
}

void test_height_field(const Vec3& forward, const Vec3& right, const Vec3& up, const char* name)
{
    Rng rng;
    const uint32_t rows = 17, cols = 23;
    const Real row_spacing = 100, col_spacing = 50;
    static float heights[rows * cols];
    static uint8_t cells[(rows - 1) * (cols - 1)];
    for (float& h : heights) h = float(rng.range(-200, 200));
    for (uint32_t i = 0; i < (rows - 1) * (cols - 1); ++i) cells[i] = uint8_t(i % 5);
    cells[3 * (cols - 1) + 4] = 255;   // a hole at row 3, column 4
    HeightFieldCookInput in = {rows, cols, heights, cells, row_spacing, col_spacing, forward, right, up, 0};
    ages::Array<uint8_t> blob(host()), again(host());
    EXPECT(cook_heightfield(&g_host.api, in, blob) == AGES_OK, "%s: cook", name);
    EXPECT(cook_heightfield(&g_host.api, in, again) == AGES_OK && same_bytes(blob, again), "%s: bytes", name);
    GeometryView view;
    EXPECT(geometry_blob_open(&g_host.api, blob.data(), blob.size(), view) == AGES_OK, "%s: open", name);
    if (!view.data) return;
    fold(view.content_hash);

    static Vec3f verts[rows * cols];
    static uint32_t indices[(rows - 1) * (cols - 1) * 6];
    uint32_t np = 0, ni = 0;
    EXPECT(geometry_triangles(view, verts, indices, &np, &ni) == AGES_OK, "%s: triangles", name);
    EXPECT(np == rows * cols && ni == ((rows - 1) * (cols - 1) - 1) * 6, "%s: %u points, %u indices", name, np, ni);

    // Every sample sits where the host put it: row along forward, column along right.
    const Real step = 400.0 / 65535;
    for (uint32_t r = 0; r < rows; ++r) {
        for (uint32_t c = 0; c < cols; ++c) {
            const Vec3 expected = forward * (r * row_spacing) + right * (c * col_spacing) + up * Real(heights[r * cols + c]);
            Real best = 1e300;
            for (uint32_t i = 0; i < np; ++i) {
                const Real d = (Vec3(verts[i]) - expected).size();
                if (d < best) best = d;
            }
            EXPECT(best <= step, "%s: sample (%u, %u) is %g cm away", name, r, c, best);
        }
    }
    for (uint32_t i = 0; i < ni; i += 3) {
        const Vec3 a(verts[indices[i]]), b(verts[indices[i + 1]]), c(verts[indices[i + 2]]);
        EXPECT(Vec3::dot(Vec3::cross(b - a, c - a), up) > 0, "%s: triangle %u faces down", name, i / 3);
    }

    // The hole is where the host put it, and the material follows its cell.
    GeomRef g = {};
    g.type = GeomType::HeightField;
    g.data = view.data;
    g.scale = Vec3(1, 1, 1);
    core::TriangleSource source;
    EXPECT(core::make_triangle_source(g, source), "%s: source", name);
    uint32_t holes = 0;
    for (uint32_t face = 0; face < (rows - 1) * (cols - 1) * 2; ++face) {
        core::Triangle tri;
        const bool solid = source.triangle(int32_t(face), tri);
        if (!solid) {
            ++holes;
            continue;
        }
        const Vec3 mid = (tri.v[0] + tri.v[1] + tri.v[2]) / 3.0;
        const uint32_t row = uint32_t(Vec3::dot(mid, forward) / row_spacing);
        const uint32_t col = uint32_t(Vec3::dot(mid, right) / col_spacing);
        EXPECT(!(row == 3 && col == 4), "%s: the hole has a triangle", name);
        EXPECT(geom_face_material_index(g, int32_t(face)) == int32_t(cells[row * (cols - 1) + col]),
               "%s: material at (%u, %u)", name, row, col);
    }
    EXPECT(holes == 2, "%s: %u missing triangles", name, holes);
}

void test_blob_errors()
{
    Vec3f points[4] = {Vec3f(Vec3(0, 0, 0)), Vec3f(Vec3(10, 0, 0)), Vec3f(Vec3(0, 10, 0)), Vec3f(Vec3(0, 0, 10))};
    ConvexCookInput in = {points, 4, -1, 0};
    ages::Array<uint8_t> blob(host());
    EXPECT(cook_convex(&g_host.api, in, blob) == AGES_OK, "tetrahedron");
    GeometryView view;
    EXPECT(geometry_blob_open(&g_host.api, blob.data() + 4, blob.size() - 4, view) == AGES_ERR_INVALID_ARG,
           "unaligned");
    EXPECT(geometry_blob_open(&g_host.api, blob.data(), blob.size() - 16, view) == AGES_ERR_CORRUPT_DATA, "truncated");
    EXPECT(geometry_blob_open(&g_host.api, blob.data(), 8, view) == AGES_ERR_CORRUPT_DATA, "tiny");
    blob[blob.size() - 1] ^= 1;
    EXPECT(geometry_blob_open(&g_host.api, blob.data(), blob.size(), view) == AGES_ERR_CORRUPT_DATA, "bit flip");
    blob[blob.size() - 1] ^= 1;
    blob[8] ^= 0x40;   // cook version
    EXPECT(geometry_blob_open(&g_host.api, blob.data(), blob.size(), view) == AGES_ERR_VERSION, "old version");
}

}  // namespace

int main()
{
    test_hulls();
    test_mesh(40, false, 0);
    test_mesh(33, true, 1);
    test_mesh(300, false, 4);   // 32-bit indices
    test_height_field(Vec3(0, 0, 1), Vec3(1, 0, 0), Vec3(0, 1, 0), "left-handed Y-up");
    test_height_field(Vec3(0, 0, -1), Vec3(1, 0, 0), Vec3(0, 1, 0), "right-handed Y-up");
    test_height_field(Vec3(1, 0, 0), Vec3(0, -1, 0), Vec3(0, 0, 1), "right-handed Z-up");
    test_height_field(Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), "left-handed Z-up");
    test_blob_errors();
    EXPECT(g_host.live == 0, "%ld allocations leaked", g_host.live);
    printf("cook hash %016llx\n", static_cast<unsigned long long>(g_hash));
    return test::finish("ages_phys_core_cook");
}
