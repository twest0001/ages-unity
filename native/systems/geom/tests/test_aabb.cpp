// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Rays, closest points and winding numbers against brute force, on a noisy
// sphere and primitives; and query_range allocates nothing.
#include <algorithm>

#include "test_geom.hpp"

namespace {

struct D3 {
    double x, y, z;
};
D3 d3(ages_vec3 v) { return {v.x, v.y, v.z}; }
D3 operator-(D3 a, D3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
D3 operator+(D3 a, D3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
D3 operator*(D3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dotd(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
D3 crossd(D3 a, D3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double len(D3 a) { return std::sqrt(dotd(a, a)); }

struct Tri {
    D3 a, b, c;
};

// Ray parameter, or a negative number for a miss.
double ray_triangle(D3 o, D3 d, const Tri& t)
{
    const D3 e1 = t.b - t.a, e2 = t.c - t.a, p = crossd(d, e2);
    const double det = dotd(e1, p);
    if (std::fabs(det) < 1e-14) return -1;
    const D3 s = o - t.a, q = crossd(s, e1);
    const double u = dotd(s, p) / det, v = dotd(d, q) / det;
    if (u < -1e-12 || v < -1e-12 || u + v > 1 + 1e-12) return -1;
    return dotd(e2, q) / det;
}

double point_triangle(D3 p, const Tri& t)
{
    const D3 ab = t.b - t.a, ac = t.c - t.a, ap = p - t.a;
    const double d1 = dotd(ab, ap), d2 = dotd(ac, ap);
    if (d1 <= 0 && d2 <= 0) return len(ap);
    const D3 bp = p - t.b;
    const double d3_ = dotd(ab, bp), d4 = dotd(ac, bp);
    if (d3_ >= 0 && d4 <= d3_) return len(bp);
    const double vc = d1 * d4 - d3_ * d2;
    if (vc <= 0 && d1 >= 0 && d3_ <= 0) return len(ap - ab * (d1 / (d1 - d3_)));
    const D3 cp = p - t.c;
    const double d5 = dotd(ab, cp), d6 = dotd(ac, cp);
    if (d6 >= 0 && d5 <= d6) return len(cp);
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return len(ap - ac * (d2 / (d2 - d6)));
    const double va = d3_ * d6 - d5 * d4;
    if (va <= 0 && d4 - d3_ >= 0 && d5 - d6 >= 0) return len(bp - (t.c - t.b) * ((d4 - d3_) / (d4 - d3_ + d5 - d6)));
    const double denom = 1 / (va + vb + vc);
    return len(ap - ab * (vb * denom) - ac * (vc * denom));
}

// Positive inside for host facing (outward = cross(b - a, c - a)).
double winding(D3 p, const std::vector<Tri>& tris)
{
    double sum = 0;
    for (const Tri& t : tris) {
        const D3 a = t.a - p, b = t.b - p, c = t.c - p;
        const double la = len(a), lb = len(b), lc = len(c);
        const double num = dotd(a, crossd(b, c));
        const double den = la * lb * lc + dotd(a, b) * lc + dotd(b, c) * la + dotd(c, a) * lb;
        sum += 2 * std::atan2(num, den);
    }
    return sum / (4 * 3.14159265358979323846);
}

template <class In, class Out>
ages_result query(Geom& g, ages_geom_spatial s, int32_t kind, const std::vector<In>& in, std::vector<Out>& out,
                  const ages_transform* place = nullptr)
{
    out.assign(in.size(), Out{});
    ages_geom_query_batch batch{};
    batch.size = sizeof(batch);
    batch.version = AGES_GEOM_QUERY_BATCH_VERSION;
    batch.kind = kind;
    batch.spatial = s;
    batch.world_from_mesh = place;
    batch.input = cview_of(in);
    batch.output = view_of(out);
    const uint64_t before = g.host.total_allocs.load();
    const ages_result r =
        g.api->query_range(g.ctx, &batch, 0, static_cast<uint32_t>(in.size()), 0);
    CHECK(g.host.total_allocs.load() == before);
    return r;
}

void build(Geom& g, ages_geom_spatial s)
{
    CHECK(g.api->spatial_build(g.ctx, s, nullptr) == AGES_OK);
}

void compare(Geom& g, ages_geom_mesh m, Rng& rng, bool closed)
{
    const Exported e = export_mesh(g, m, AGES_GEOM_EXPORT_SOURCE_IDS);
    std::vector<Tri> tris(e.indices.size() / 3);
    for (size_t i = 0; i < tris.size(); ++i)
        tris[static_cast<size_t>(e.source_triangle[i])] = {d3(e.positions[e.indices[3 * i]]),
                                                           d3(e.positions[e.indices[3 * i + 1]]),
                                                           d3(e.positions[e.indices[3 * i + 2]])};
    ages_geom_spatial s{};
    CHECK(g.api->spatial_create(g.ctx, m, AGES_GEOM_SPATIAL_WINDING, &s) == AGES_OK);
    build(g, s);

    const int n = 1000;
    std::vector<ages_geom_ray> rays(n);
    std::vector<ages_geom_point_query> points(n);
    std::vector<ages_vec3> where(n);
    for (int i = 0; i < n; ++i) {
        ages_geom_ray& r = rays[i];
        r.origin = {rng.range(-3, 3), rng.range(-3, 3), rng.range(-3, 3)};
        ages_vec3 d = sub({rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)}, r.origin);
        const float l = std::sqrt(dot(d, d));
        r.direction = {d.x / l, d.y / l, d.z / l};
        r.max_distance = i % 3 == 0 ? rng.range(0.5f, 4) : 0;
        where[i] = {rng.range(-2, 2), rng.range(-2, 2), rng.range(-2, 2)};
        points[i] = {where[i], i % 3 == 0 ? rng.range(0.05f, 1) : 0};
    }

    std::vector<ages_geom_ray_hit> hits, any;
    CHECK(query(g, s, AGES_GEOM_QUERY_RAY_NEAREST, rays, hits) == AGES_OK);
    CHECK(query(g, s, AGES_GEOM_QUERY_RAY_ANY, rays, any) == AGES_OK);
    int hit_count = 0;
    for (int i = 0; i < n; ++i) {
        const D3 o = d3(rays[i].origin), d = d3(rays[i].direction);
        const double limit = rays[i].max_distance > 0 ? rays[i].max_distance : 1e30;
        double best = 1e300;
        for (const Tri& t : tris) {
            const double at = ray_triangle(o, d, t);
            if (at >= 0 && at <= limit) best = std::min(best, at);
        }
        const ages_geom_ray_hit& h = hits[i];
        CHECK((h.triangle >= 0) == (best < 1e300));
        CHECK((any[i].triangle >= 0) == (best < 1e300));
        if (h.triangle < 0) continue;
        ++hit_count;
        CHECK(std::fabs(h.distance - best) <= 1e-5 * (1 + best));
        // The reported triangle and barycentrics (host vertex order) give the
        // hit point; the normal is the triangle's facing.
        const Tri& t = tris[static_cast<size_t>(h.triangle)];
        const D3 p = t.a * (1.0 - h.bary_b - h.bary_c) + t.b * h.bary_b + t.c * h.bary_c;
        CHECK(len(p - (o + d * h.distance)) < 1e-4);
        const D3 facing = crossd(t.b - t.a, t.c - t.a);
        CHECK(dotd(facing * (1 / len(facing)), d3(h.normal)) > 0.999);
    }
    CHECK(hit_count > n / 10);

    std::vector<ages_geom_closest> closest;
    CHECK(query(g, s, AGES_GEOM_QUERY_CLOSEST_POINT, points, closest) == AGES_OK);
    for (int i = 0; i < n; ++i) {
        const D3 p = d3(where[i]);
        double best = 1e300;
        for (const Tri& t : tris) best = std::min(best, point_triangle(p, t));
        const double limit = points[i].max_distance > 0 ? points[i].max_distance : 1e30;
        const ages_geom_closest& c = closest[i];
        CHECK((c.triangle >= 0) == (best <= limit));
        if (c.triangle < 0) continue;
        CHECK(std::fabs(c.distance - best) <= 1e-6 * (1 + best));
        const Tri& t = tris[static_cast<size_t>(c.triangle)];
        const D3 q = t.a * (1.0 - c.bary_b - c.bary_c) + t.b * c.bary_b + t.c * c.bary_c;
        CHECK(len(q - d3(c.point)) < 1e-4);
    }

    std::vector<float> numbers;
    CHECK(query(g, s, AGES_GEOM_QUERY_WINDING, where, numbers) == AGES_OK);
    if (closed) {
        for (int i = 0; i < n; ++i) {
            const double exact = winding(d3(where[i]), tris);
            CHECK(std::fabs(numbers[i] - exact) < 0.05);
        }
    }

    // Placed: queries and results are in the outer space.
    ages_transform place{};
    place.rot = {0, 0.70710678f, 0, 0.70710678f};
    place.pos = {5, 6, 7};
    place.scale = {2, 2, 2};
    const std::vector<ages_geom_point_query> outer = {{{5, 6, 17}, 0}};
    std::vector<ages_geom_closest> placed;
    CHECK(query(g, s, AGES_GEOM_QUERY_CLOSEST_POINT, outer, placed, &place) == AGES_OK);
    // (5, 6, 17) is (-5, 0, 0) in mesh space.
    double best = 1e300;
    for (const Tri& t : tris) best = std::min(best, point_triangle({-5, 0, 0}, t));
    CHECK(std::fabs(placed[0].distance - 2 * best) < 1e-4);
    place.scale = {2, 1, 2};
    CHECK(query(g, s, AGES_GEOM_QUERY_CLOSEST_POINT, outer, placed, &place) == AGES_ERR_INVALID_ARG);

    // Stale after any change to the mesh, until rebuilt.
    CHECK(g.api->mesh_fill_triangles(g.ctx, m, AGES_GEOM_KEY_GROUP, 1) == AGES_OK);
    CHECK(query(g, s, AGES_GEOM_QUERY_CLOSEST_POINT, points, closest) == AGES_ERR_STATE);
    build(g, s);
    CHECK(query(g, s, AGES_GEOM_QUERY_CLOSEST_POINT, points, closest) == AGES_OK);
    CHECK(g.api->spatial_destroy(g.ctx, s) == AGES_OK);
}

}  // namespace

int main()
{
    Geom g;
    Rng rng(3);

    Arrays noisy = rich_arrays(g, 24, 32);
    for (ages_vec3& p : noisy.positions) {
        // The same noise for every copy of a position, so the surface stays closed.
        const float k = 1 + 0.25f * std::sin(7 * p.x) * std::sin(5 * p.y + 1) * std::sin(6 * p.z + 2);
        p = {p.x * k, p.y * k, p.z * k};
    }
    const ages_geom_mesh m = g.mesh();
    const ages_geom_mesh_desc d = noisy.desc();
    CHECK(g.api->mesh_set_arrays(g.ctx, m, &d, nullptr) == AGES_OK);
    CHECK(g.inspect(m).problems == 0);
    compare(g, m, rng, true);

    for (int32_t kind : {AGES_GEOM_PRIM_BOX, AGES_GEOM_PRIM_CAPSULE, AGES_GEOM_PRIM_PLANE}) {
        CHECK(g.primitive(m, kind, {1, 1, 1}) == AGES_OK);
        compare(g, m, rng, kind != AGES_GEOM_PRIM_PLANE);
    }

    g.close();
    CHECK(g.host.errors_logged.load() == 0);
    std::printf("AGES-PASS geom aabb\n");
    return 0;
}
