// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Golden manifold cases for every pair kind, ghost-contact checks on flat meshes and
// height fields, and swept contacts.
//
// Axis literals here are test geometry: z is the test scene's vertical.

#include "core_common.hpp"
#include "epic/core/cook/cook.hpp"
#include "tests/test_support.hpp"

using namespace ages::phys;
using test::at;
using test::Rng;

namespace {

TestHost g_host;
ages::Host host() { return ages::Host(&g_host.api); }
alignas(16) uint8_t g_scratch_memory[1 << 18];
ContactScratch* g_scratch;

const Vec3 kUp(0, 0, 1);

struct Asset {
    ages::Array<uint8_t> blob;
    GeometryView view = {};
    Asset() : blob(host()) {}
    bool open() { return geometry_blob_open(&g_host.api, blob.data(), blob.size(), view) == AGES_OK; }
    GeomRef ref() const
    {
        GeomRef g = {};
        g.type = view.type;
        g.flags = view.geom_flags;
        g.data = view.data;
        g.margin = view.margin;
        g.scale = Vec3(1, 1, 1);
        return g;
    }
};

bool cook_box_hull(const Vec3& half, Asset& out)
{
    Vec3f points[8];
    for (int i = 0; i < 8; ++i) {
        points[i] = Vec3f(Vec3(i & 1 ? half.x : -half.x, i & 2 ? half.y : -half.y, i & 4 ? half.z : -half.z));
    }
    ConvexCookInput in = {points, 8, -1, 0};
    return cook_convex(&g_host.api, in, out.blob) == AGES_OK && out.open();
}

// side x side vertices, spacing cm, centred on the origin; height(x, y) gives z.
template <class Height>
bool cook_grid(uint32_t side, Real spacing, Height height, Asset& out)
{
    ages::Array<Vec3f> points(host());
    ages::Array<uint32_t> indices(host());
    if (!points.resize(side * side) || !indices.resize((side - 1) * (side - 1) * 6)) return false;
    const Real offset = spacing * (side - 1) / 2;
    for (uint32_t y = 0; y < side; ++y) {
        for (uint32_t x = 0; x < side; ++x) {
            const Real px = x * spacing - offset, py = y * spacing - offset;
            points[y * side + x] = Vec3f(Vec3(px, py, height(px, py)));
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
    MeshCookInput in = {points.data(), side * side, indices.data(), n, nullptr, 0};
    return cook_mesh(&g_host.api, in, out.blob) == AGES_OK && out.open();
}

struct Manifold {
    ContactPointf p[kMaxMeshManifoldPoints];
    int32_t count = 0;
};

// Runs the pair and checks what every manifold must satisfy.
Manifold run(const GeomRef& a, const RigidTransform3& ta, const GeomRef& b, const RigidTransform3& tb, const char* what,
             uint32_t flags = kManifoldSmoothEdges | kManifoldCullBackFaces)
{
    Manifold m;
    ManifoldSettings settings = {2.0, 0.0, flags, 0};
    ManifoldSink sink = {m.p, kMaxMeshManifoldPoints, 0};
    const bool any = generate_manifold(a, ta, b, tb, settings, nullptr, g_scratch, sink);
    EXPECT(sink.count <= sink.capacity, "%s: %d points overflow", what, sink.count);
    m.count = sink.count < sink.capacity ? sink.count : sink.capacity;
    EXPECT(any == (m.count > 0), "%s: returned %d with %d points", what, int(any), m.count);
    for (int32_t i = 0; i < m.count; ++i) {
        const ContactPointf& p = m.p[i];
        const Vec3 n = tb.rotation.rotate_vector(Vec3(p.shape_contact_normal));
        const Vec3 pa = ta.rotation.rotate_vector(Vec3(p.shape_contact_points[0])) + ta.translation;
        const Vec3 pb = tb.rotation.rotate_vector(Vec3(p.shape_contact_points[1])) + tb.translation;
        EXPECT(fabs(n.size() - 1) < 1e-4, "%s: normal length %g", what, n.size());
        EXPECT(fabs(Vec3::dot(pa - pb, n) - p.phi) < 2e-3, "%s: phi %g, points say %g", what, p.phi,
               Vec3::dot(pa - pb, n));
    }
    return m;
}

Real deepest(const Manifold& m)
{
    Real d = 1e300;
    for (int32_t i = 0; i < m.count; ++i) d = m.p[i].phi < d ? m.p[i].phi : d;
    return d;
}

// Every normal (world, from b towards a) equals expected and the deepest point is phi.
void expect_contact(const Manifold& m, const RigidTransform3& tb, const Vec3& expected, Real phi, int32_t min_points,
                    int32_t max_points, const char* what, Real normal_tolerance = 2e-3)
{
    EXPECT(m.count >= min_points && m.count <= max_points, "%s: %d points", what, m.count);
    if (m.count == 0) return;
    EXPECT(fabs(deepest(m) - phi) < 1e-3, "%s: depth %.6f, expected %.6f", what, deepest(m), phi);
    for (int32_t i = 0; i < m.count; ++i) {
        const Vec3 n = tb.rotation.rotate_vector(Vec3(m.p[i].shape_contact_normal));
        EXPECT((n - expected).size() < normal_tolerance, "%s: normal %d is (%g %g %g)", what, i, n.x, n.y, n.z);
    }
}

struct Kind {
    const char* name;
    GeomRef ref;
    Real half_height;
    int32_t cls;   // 0 sphere, 1 capsule, 2 flat-bottomed
};

void test_convex_pairs()
{
    Asset hull;
    EXPECT(cook_box_hull(Vec3(10, 10, 10), hull), "box hull");
    const Kind kinds[4] = {
        {"sphere", test::sphere(10), 10, 0},
        {"capsule", test::capsule(Vec3(-10, 0, 0), Vec3(10, 0, 0), 5), 5, 1},
        {"box", test::box(Vec3(10, 10, 10)), 10, 2},
        {"convex", hull.ref(), 10, 2},
    };
    char what[96];
    for (const Kind& a : kinds) {
        for (const Kind& b : kinds) {
            for (int c = 0; c < 6; ++c) {
                    const Real gap = (c % 3 - 1) * 0.5, turn = c < 3 ? 0.0 : 0.5;
                    // Turning about the vertical keeps every height; it makes capsules cross.
                    const bool both_capsules = a.cls == 1 && b.cls == 1;
                    const RigidTransform3 ta = at(Vec3(3, -2, 1));
                    const RigidTransform3 tb = at(Vec3(3, -2, 1 + a.half_height + b.half_height + gap),
                                                  Rotation3::from_axis_angle(kUp, turn));
                    snprintf(what, sizeof what, "%s on %s gap %g turn %g", b.name, a.name, gap, turn);
                    int32_t min_points = 1, max_points = 1;
                    if (a.cls == 2 && b.cls == 2) min_points = max_points = 4;
                    if ((a.cls == 1 && b.cls == 2) || (a.cls == 2 && b.cls == 1)) min_points = max_points = 2;
                    if (both_capsules && turn == 0) min_points = max_points = 2;
                    if (a.cls == 2 && b.cls == 2 && turn != 0) max_points = 4;
                    const Manifold m = run(a.ref, ta, b.ref, tb, what);
                    expect_contact(m, tb, -kUp, gap, min_points, max_points, what);
                    // The other order: same depth, opposite normal.
                    const Manifold r = run(b.ref, tb, a.ref, ta, what);
                    expect_contact(r, ta, kUp, gap, min_points, max_points, what);
            }
            // Beyond the cull distance there is nothing.
            const Manifold far = run(a.ref, at(Vec3()), b.ref, at(Vec3(0, 0, a.half_height + b.half_height + 2.5)), "far");
            EXPECT(far.count == 0, "%s/%s: %d points past the cull distance", a.name, b.name, far.count);
        }
    }

    // Box resting on a box: the four corners of the smaller face.
    const Manifold m = run(test::box(Vec3(50, 50, 10)), at(Vec3()), test::box(Vec3(10, 10, 10)),
                           at(Vec3(0, 0, 19.999)), "box on box");
    EXPECT(m.count == 4, "box on box: %d points", m.count);
    uint32_t corners = 0;
    for (int32_t i = 0; i < m.count; ++i) {
        const Vec3 p(m.p[i].shape_contact_points[1]);
        EXPECT(fabs(m.p[i].phi + 0.001) < 1e-4, "box on box: depth %.7f", m.p[i].phi);
        EXPECT(fabs(fabs(p.x) - 10) < 1e-4 && fabs(fabs(p.y) - 10) < 1e-4 && fabs(p.z + 10) < 1e-4,
               "box on box: point %g %g %g", p.x, p.y, p.z);
        corners |= 1u << ((p.x > 0 ? 1 : 0) + (p.y > 0 ? 2 : 0));
    }
    EXPECT(corners == 15, "box on box: corner mask %u", corners);

    // Edge across edge: one point.
    const Rotation3 roll = Rotation3::from_axis_angle(Vec3(1, 0, 0), 0.78539816339744831);
    const Rotation3 pitch = Rotation3::from_axis_angle(Vec3(0, 1, 0), 0.78539816339744831);
    const Real reach = 10 * sqrt(2.0);
    const Manifold e = run(test::box(Vec3(40, 10, 10)), at(Vec3(), roll), test::box(Vec3(10, 40, 10)),
                           at(Vec3(0, 0, 2 * reach - 0.3), pitch), "edge on edge");
    expect_contact(e, at(Vec3(), pitch), -kUp, -0.3, 1, 1, "edge on edge");
}

void check_floor(const GeomRef& floor, const char* name)
{
    char what[96];
    Asset hull;
    EXPECT(cook_box_hull(Vec3(12, 12, 12), hull), "box hull");
    const GeomRef shapes[4] = {test::sphere(10), test::capsule(Vec3(-30, 0, 0), Vec3(30, 0, 0), 5),
                               test::box(Vec3(15, 25, 8)), hull.ref()};
    const Real lift[4] = {10, 5, 8, 12};
    const int32_t most[4] = {4, 4, 4, 4};
    Rng rng;
    // Flat ground made of many triangles: whatever edge or vertex the shape lies on,
    // every normal must be the ground's. As in 5.9, a normal within 0.998 of the face
    // normal (3.6 degrees) is accepted as it is.
    const Real smooth = sqrt(2 * (1 - 0.998)) + 1e-4;
    for (int i = 0; i < 4000; ++i) {
        const int k = i % 4;
        const Real depth = rng.range(0.01, 1.5);
        Real x = rng.range(-90, 90), y = rng.range(-90, 90);
        if (i % 3 == 0) {   // on a grid line or a vertex
            x = 50 * int(x / 50);
            if (i % 2 == 0) y = 50 * int(y / 50);
        }
        const Rotation3 yaw = Rotation3::from_axis_angle(kUp, i % 5 == 0 ? 0.0 : rng.range(-3.1, 3.1));
        const RigidTransform3 tm = at(Vec3(x, y, lift[k] - depth), yaw);
        snprintf(what, sizeof what, "%s: shape %d case %d", name, k, i);
        const Manifold m = run(floor, at(Vec3()), shapes[k], tm, what);
        expect_contact(m, tm, -kUp, -depth, k == 0 ? 1 : 2, most[k], what, smooth);
        const Manifold r = run(shapes[k], tm, floor, at(Vec3()), what);
        expect_contact(r, at(Vec3()), kUp, -depth, k == 0 ? 1 : 2, most[k], what, smooth);
    }
    const Manifold below = run(floor, at(Vec3()), shapes[0], at(Vec3(10, 10, -9)), "below");
    EXPECT(below.count == 0, "%s: %d contacts from the back side", name, below.count);
    const Manifold above = run(floor, at(Vec3()), shapes[0], at(Vec3(10, 10, 13)), "above");
    EXPECT(above.count == 0, "%s: %d contacts past the cull distance", name, above.count);
}

void test_meshes()
{
    Asset flat;
    EXPECT(cook_grid(5, 50, [](Real, Real) { return 0.0; }, flat), "flat grid");
    check_floor(flat.ref(), "flat mesh");

    // A ridge along y: a sphere on top touches with a vertical normal, one on a slope
    // with the slope's normal.
    Asset roof;
    EXPECT(cook_grid(5, 50, [](Real x, Real) { return -0.5 * fabs(x); }, roof), "roof");
    const RigidTransform3 top = at(Vec3(0, 17, 9.8));
    expect_contact(run(roof.ref(), at(Vec3()), test::sphere(10), top, "ridge"), top, -kUp, -0.2, 1, 2, "ridge");
    const Vec3 slope = Vec3(0.5, 0, 1).get_safe_normal(0);
    const RigidTransform3 side = at(Vec3(60, 17, -30) + slope * 9.8);
    expect_contact(run(roof.ref(), at(Vec3()), test::sphere(10), side, "slope"), side, -slope, -0.2, 1, 2, "slope");

    // A valley: the concave edge takes the face normals, never anything between.
    Asset valley;
    EXPECT(cook_grid(5, 50, [](Real x, Real) { return 0.5 * fabs(x); }, valley), "valley");
    const RigidTransform3 low = at(Vec3(0, 17, 10 * sqrt(1.25) - 0.2));
    const Manifold v = run(valley.ref(), at(Vec3()), test::sphere(10), low, "valley");
    EXPECT(v.count == 2, "valley: %d points", v.count);
    for (int32_t i = 0; i < v.count; ++i) {
        const Vec3 n(v.p[i].shape_contact_normal);
        EXPECT(fabs(fabs(n.x) - 0.5 / sqrt(1.25)) < 1e-3 && n.z < 0, "valley: normal %g %g %g", n.x, n.y, n.z);
    }

    // A platform edge: past the boundary a contact still pushes along the face.
    const RigidTransform3 over = at(Vec3(104, 3, 8));
    expect_contact(run(flat.ref(), at(Vec3()), test::sphere(10), over, "boundary"), over, -kUp,
                   sqrt(16.0 + 64.0) - 10, 1, 2, "boundary");

    // A turned and moved mesh.
    const Rotation3 tilt = Rotation3::from_axis_angle(Vec3(1, 1, 0).get_safe_normal(0), 0.9);
    const RigidTransform3 floor = at(Vec3(10, -20, 30), tilt);
    const Vec3 up = tilt.rotate_vector(kUp);
    const RigidTransform3 box = at(floor.translation + tilt.rotate_vector(Vec3(20, 30, 14.5)), tilt);
    expect_contact(run(flat.ref(), floor, test::box(Vec3(15, 15, 15)), box, "tilted"), box, -up, -0.5, 4, 4, "tilted");

    // No contacts between two meshes.
    EXPECT(run(flat.ref(), at(Vec3()), roof.ref(), at(Vec3()), "mesh mesh").count == 0, "mesh against mesh");
}

void test_height_fields()
{
    static float heights[5 * 5] = {};
    static uint8_t cells[4 * 4] = {};
    cells[1 * 4 + 2] = 255;   // row 1, column 2
    // Local x = right, y = forward, z = up, with the first sample at (-100, -100).
    HeightFieldCookInput in = {5, 5, heights, cells, 50, 50, Vec3(0, 1, 0), Vec3(1, 0, 0), Vec3(0, 0, 1), 0};
    Asset field;
    EXPECT(cook_heightfield(&g_host.api, in, field.blob) == AGES_OK && field.open(), "height field");
    const RigidTransform3 origin = at(Vec3(-100, -100, 0));
    const GeomRef ball = test::sphere(10);
    const RigidTransform3 hole = at(Vec3(25, -25, 9.9));
    EXPECT(run(field.ref(), origin, ball, hole, "hole").count == 0, "sphere in a hole touches the field");
    const RigidTransform3 solid = at(Vec3(-25, -25, 9.9));
    expect_contact(run(field.ref(), origin, ball, solid, "cell"), solid, -kUp, -0.1, 1, 1, "cell");

    // The same ghost-contact sweep as the mesh, on a field without holes.
    static uint8_t none[4 * 4] = {};
    in.cell_materials = none;
    Asset full;
    EXPECT(cook_heightfield(&g_host.api, in, full.blob) == AGES_OK && full.open(), "full field");
    Rng rng;
    char what[64];
    for (int i = 0; i < 1000; ++i) {
        const Real depth = rng.range(0.01, 1.0);
        const Real x = rng.range(-80, 80), y = rng.range(-80, 80);
        const RigidTransform3 tm = at(Vec3(x, y, 8 - depth));
        snprintf(what, sizeof what, "field box %d", i);
        const Manifold m = run(full.ref(), origin, test::box(Vec3(15, 25, 8)), tm, what);
        expect_contact(m, tm, -kUp, -depth, 2, 4, what);
    }
}

void expect_sweep(const GeomRef& a, const Vec3& from, const Vec3& to, const GeomRef& b, Real toi, const char* what)
{
    ContactPoint p;
    Real t = -1;
    const bool hit = generate_swept_contact(a, at(from), at(to), b, at(Vec3()), 0.0, 0.5, p, t);
    EXPECT(hit == (toi >= 0), "%s: hit %d", what, int(hit));
    if (!hit || toi < 0) return;
    EXPECT(fabs(t - toi) < 1e-5, "%s: toi %.7f, expected %.7f", what, t, toi);
    EXPECT(fabs(p.phi + 0.5) < 1e-5, "%s: phi %g", what, p.phi);
    EXPECT((p.shape_contact_normal - kUp).size() < 1e-4, "%s: normal %g %g %g", what, p.shape_contact_normal.x,
           p.shape_contact_normal.y, p.shape_contact_normal.z);
}

void test_swept()
{
    Asset hull, flat;
    EXPECT(cook_box_hull(Vec3(20, 20, 10), hull), "box hull");
    EXPECT(cook_grid(5, 50, [](Real, Real) { return 10.0; }, flat), "floor");
    const GeomRef floors[4] = {test::box(Vec3(40, 40, 10)), hull.ref(), test::sphere(10), flat.ref()};
    const char* names[4] = {"box", "convex", "sphere", "mesh"};
    const GeomRef movers[3] = {test::sphere(10), test::box(Vec3(10, 10, 10)),
                               test::capsule(Vec3(-5, 0, 0), Vec3(5, 0, 0), 10)};
    char what[64];
    for (int f = 0; f < 4; ++f) {
        for (int m = 0; m < 3; ++m) {
            // Surfaces meet when the mover's centre is at 20; the hit is where the
            // penetration reaches 0.5.
            const Vec3 centre(f == 2 ? 0 : 7, f == 2 ? 0 : -3, 0);
            snprintf(what, sizeof what, "sweep %d onto %s", m, names[f]);
            expect_sweep(movers[m], centre + kUp * 100, centre - kUp * 100, floors[f], (100 - 19.5) / 200, what);
            expect_sweep(movers[m], centre + kUp * 100, centre + kUp * 40, floors[f], -1, what);
            expect_sweep(movers[m], centre + kUp * 20, centre + kUp * 100, floors[f], -1, what);
        }
    }
}

}  // namespace

int main()
{
    g_scratch = contact_scratch_init(g_scratch_memory, sizeof g_scratch_memory);
    EXPECT(g_scratch != nullptr, "scratch");
    test_convex_pairs();
    test_meshes();
    test_height_fields();
    test_swept();
    EXPECT(g_host.live == 0, "%ld allocations leaked", g_host.live);
    return test::finish("ages_phys_core_manifold");
}
