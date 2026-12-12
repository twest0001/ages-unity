// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/ClothingSystemRuntimeCommon/Private/Utils/ClothingMeshUtils.cpp
//   (GenerateMeshToMeshVertData, Single/MultipleSkinningDataForVertex, FixZeroWeightVertices,
//   GetPointBaryAndDist(WithNormals), CoplanarityParam and its solvers, ComputeVertexContributions,
//   ComputeAveragedNormals); Engine/Source/Runtime/ClothingSystemRuntimeCommon/Public/PointWeightMap.h
//   (IsBelowThreshold)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changed from 5.9:
//  - The candidate search is our own triangle tree and is exact (5.9 narrows the
//    candidates with a bounding-box query first); ties go to the lower triangle.
//  - Normals are front face = cross(b - a, c - a) (normals.hpp). The embedding is
//    solved with offsets along those normals, which wrap_deform inverts.
//  - cbrt and cos(acos(t) / 3) are Newton iterations (basic IEEE operations only),
//    so cooks are identical on every OS. No libm.
//  - Vertices are processed through parallel_chunks.

#include <math.h>  // __builtin_sqrt only

#include "ages/cloth/solver.hpp"

#include "../mesh/normals.hpp"
#include "cook.hpp"
#include "sort.hpp"

namespace ages {
namespace cloth {

namespace {

constexpr int32_t kInfluences = kMaxInfluencesPerRenderVertex;
constexpr double kSmallD = 1.e-8;

inline double sqrt_d(double x) { return __builtin_sqrt(x); }
inline double abs_d(double x) { return x < 0 ? -x : x; }

struct D3 {
    double x, y, z;
};
inline D3 d3(const Vec3& v) { return D3{v.x, v.y, v.z}; }
inline D3 sub(const D3& a, const D3& b) { return D3{a.x - b.x, a.y - b.y, a.z - b.z}; }
inline D3 add(const D3& a, const D3& b) { return D3{a.x + b.x, a.y + b.y, a.z + b.z}; }
inline D3 mul(const D3& a, double s) { return D3{a.x * s, a.y * s, a.z * s}; }
inline double dot(const D3& a, const D3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline D3 cross(const D3& a, const D3& b)
{
    return D3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// FMath::ClosestPointOnTriangleToPoint (Voronoi regions).
D3 closest_on_triangle(const D3& p, const D3& a, const D3& b, const D3& c)
{
    const D3 ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
    const double d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const D3 bp = sub(p, b);
    const double d3_ = dot(ab, bp), d4 = dot(ac, bp);
    if (d3_ >= 0 && d4 <= d3_) return b;
    const double vc = d1 * d4 - d3_ * d2;
    if (vc <= 0 && d1 >= 0 && d3_ <= 0) return add(a, mul(ab, d1 / (d1 - d3_)));
    const D3 cp = sub(p, c);
    const double d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return add(a, mul(ac, d2 / (d2 - d6)));
    const double va = d3_ * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3_) >= 0 && (d5 - d6) >= 0) return add(b, mul(sub(c, b), (d4 - d3_) / ((d4 - d3_) + (d5 - d6))));
    const double denom = 1.0 / (va + vb + vc);
    return add(a, add(mul(ab, vb * denom), mul(ac, vc * denom)));
}

// FMath::ComputeBaryCentric2D.
D3 barycentric(const D3& p, const D3& a, const D3& b, const D3& c)
{
    const D3 tri = cross(sub(b, a), sub(c, a));
    const double size_sq = dot(tri, tri);
    if (size_sq <= kSmallD) return D3{0, 0, 0};
    const D3 n = mul(tri, 1.0 / sqrt_d(size_sq));
    const double inv = 1.0 / dot(n, tri);
    const double u = dot(n, cross(sub(b, p), sub(c, p))) * inv;
    const double v = dot(n, cross(sub(c, p), sub(a, p))) * inv;
    return D3{u, v, 1.0 - u - v};
}

// ---- deterministic double functions ------------------------------------------

double cbrt_nonneg(double x)  // x >= 0
{
    if (!(x > 0) || x > 1.7e308) return x;
    uint64_t bits;
    __builtin_memcpy(&bits, &x, 8);
    bits = bits / 3 + (uint64_t(0x2A9F7893) << 32);  // exponent/3 first guess
    double y;
    __builtin_memcpy(&y, &bits, 8);
    for (int i = 0; i < 8; ++i) y = (2.0 * y + x / (y * y)) / 3.0;
    return y;
}

// cos(acos(t) / 3): the largest root of 4c^3 - 3c - t = 0, Newton from above.
// t is clamped as FMath::Acos clamps (NaN counts as 1).
double cos_third_acos(double t)
{
    t = t < -1.0 ? -1.0 : (t < 1.0 ? t : 1.0);
    double c = 1.0;
    for (int i = 0; i < 64; ++i) {
        const double df = 12.0 * c * c - 3.0;
        if (!(df > 0)) break;
        const double next = c - (4.0 * c * c * c - 3.0 * c - t) / df;
        if (!(next < c)) break;
        c = next;
    }
    return c < 0.5 ? 0.5 : c;
}

// ---- 5.9 root solvers ----------------------------------------------------------

bool nearly_zero(double v, double tolerance = kSmallD) { return abs_d(v) <= tolerance; }

int32_t quadratic_roots(double a, double b, double out[])
{
    double d = 0.25 * a * a - b;
    if (d >= 0.0) {
        d = sqrt_d(d);
        out[0] = -0.5 * a - d;
        out[1] = -0.5 * a + d;
        return 2;
    }
    return 0;
}

int32_t cubic_roots(double a, double b, double c, double out[])
{
    const double a2 = a * a;
    double p = (a2 - 3.0 * b) / 9.0;
    const double q = (a * (2.0 * a2 - 9.0 * b) + 27.0 * c) / 54.0;
    const double p3 = p * p * p;
    const double q2 = q * q;
    if (q2 <= (p3 + kSmallD)) {  // three real roots
        const double cos_t = cos_third_acos(q / sqrt_d(p3));
        const double s = sqrt_d(1.0 - cos_t * cos_t);  // sin(T / 3), T / 3 in [0, pi / 3]
        const double half_sqrt3 = 0.86602540378443864676;
        a /= 3.0;
        p = -2.0 * sqrt_d(p);
        out[0] = p * cos_t - a;
        out[1] = p * (-0.5 * cos_t - half_sqrt3 * s) - a;  // cos((T + 2 pi) / 3)
        out[2] = p * (-0.5 * cos_t + half_sqrt3 * s) - a;  // cos((T - 2 pi) / 3)
        return 3;
    }
    double r1 = cbrt_nonneg(abs_d(q) + sqrt_d(q2 - p3));
    if (q > 0.0) r1 = -r1;
    double r2 = 0.0;
    if (!nearly_zero(a)) r2 = p / r1;
    a /= 3.0;
    out[0] = (r1 + r2) - a;
    if (!nearly_zero(0.86602540378443864676 * (r1 - r2))) return 1;
    out[1] = -0.5 * (r1 + r2) - a;
    return 2;
}

int32_t quadratic_solve(const double coeffs[3], double out[])
{
    const double a = coeffs[0], b = coeffs[1], c = coeffs[2];
    if (nearly_zero(a)) {
        if (nearly_zero(b)) return 0;
        out[0] = -c / b;
        return 1;
    }
    return quadratic_roots(b / a, c / a, out);
}

int32_t cubic_solve(const double coeffs[4], double out[])
{
    const double a = coeffs[0], b = coeffs[1], c = coeffs[2], d = coeffs[3];
    if (nearly_zero(a)) {
        const double q[3] = {b, c, d};
        return quadratic_solve(q, out);
    }
    return cubic_roots(b / a, c / a, d / a, out);
}

constexpr int kMaxRootsAndExtrema = 5;

double triple_product(const Vec3& a, const Vec3& b, const Vec3& c)
{
    return double(Vec3::dot(a, Vec3::cross(b, c)));
}

// FPlane4f(A, B, C).
struct Plane {
    Vec3 n;
    Real w;
    Plane(const Vec3& a, const Vec3& b, const Vec3& c) : n(Vec3::cross(b - a, c - a).get_safe_normal()), w(Vec3::dot(a, n)) {}
    Real dot(const Vec3& p) const { return Vec3::dot(n, p) - w; }
    Vec3 project(const Vec3& p) const { return p - n * dot(p); }
};

int32_t coplanarity_param(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& oa, const Vec3& ob, const Vec3& oc,
                          const Vec3& point, double out[kMaxRootsAndExtrema])
{
    const Vec3 pa = a - point, pb = b - point, pc = c - point;
    const double coeffs[4] = {
        triple_product(oa, ob, oc),
        triple_product(pa, ob, oc) + triple_product(oa, pb, oc) + triple_product(oa, ob, pc),
        triple_product(pa, pb, oc) + triple_product(pa, ob, pc) + triple_product(oa, pb, pc),
        triple_product(pa, pb, pc),
    };
    if (nearly_zero(coeffs[3])) {  // already coplanar with the triangle
        out[0] = -double(Plane(a, b, c).dot(point));
        return 1;
    }
    // Near double roots: extrema where the cubic is close to zero.
    const double tolerance = 0.1 * (abs_d(coeffs[0]) + abs_d(coeffs[1]) + abs_d(coeffs[2]) + abs_d(coeffs[3]));
    const double derivative[3] = {3.0 * coeffs[0], 2.0 * coeffs[1], coeffs[2]};
    double extrema[2] = {};
    const int32_t extrema_count = quadratic_solve(derivative, extrema);
    int32_t used = 0;
    for (int32_t i = 0; i < extrema_count; ++i) {
        const double x = extrema[i];
        const double value = coeffs[0] * x * x * x + coeffs[1] * x * x + coeffs[2] * x + coeffs[3];
        if (nearly_zero(value, tolerance)) out[used++] = x;
    }
    double roots[3] = {};
    const int32_t root_count = cubic_solve(coeffs, roots);
    for (int32_t i = 0; i < root_count && used + i < kMaxRootsAndExtrema; ++i) out[used + i] = roots[i];
    int32_t count = used + root_count;
    if (count > kMaxRootsAndExtrema) count = kMaxRootsAndExtrema;
    // Smallest magnitude first (insertion sort: stable, so ties keep their order).
    for (int32_t i = 1; i < count; ++i) {
        const double v = out[i];
        int32_t j = i;
        for (; j > 0 && abs_d(out[j - 1]) > abs_d(v); --j) out[j] = out[j - 1];
        out[j] = v;
    }
    return count;
}

void bary_and_dist(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& point, Real out[4])
{
    const Plane plane(a, b, c);
    const D3 bary = barycentric(d3(plane.project(point)), d3(a), d3(b), d3(c));
    out[0] = Real(bary.x), out[1] = Real(bary.y), out[2] = Real(bary.z), out[3] = plane.dot(point);
}

// (b, w) with point = sum b_k * (P_k + w * N_k). Adapted from the cloth CCD paper
// [Bridson et al. 2002]; falls back to the triangle plane.
void bary_and_dist_with_normals(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& na, const Vec3& nb,
                                const Vec3& nc, const Vec3& point, Real out[4])
{
    double w[kMaxRootsAndExtrema] = {};
    const int32_t count = coplanarity_param(a, b, c, na, nb, nc, point, w);
    if (count == 0) {
        bary_and_dist(a, b, c, point, out);
        return;
    }
    const D3 closest = closest_on_triangle(d3(point), d3(a), d3(b), d3(c));
    const D3 away = sub(d3(point), closest);
    const Real distance = Real(sqrt_d(dot(away, away)));

    Real best[4] = {0, 0, 0, 0};
    Real best_distance_sq = Real(3.4e38);
    bool found = false;
    for (int32_t i = 0; i < count; ++i) {
        if (abs_d(w[i]) > double(3 * distance)) continue;
        const Real wi = Real(w[i]);
        const Vec3 aw = a + na * wi, bw = b + nb * wi, cw = c + nc * wi;
        const D3 tri = cross(sub(d3(bw), d3(aw)), sub(d3(cw), d3(aw)));
        if (dot(tri, tri) <= kSmallD) continue;
        const D3 bary = barycentric(d3(Plane(aw, bw, cw).project(point)), d3(aw), d3(bw), d3(cw));
        const Real x = Real(bary.x), y = Real(bary.y), z = Real(bary.z);
        if (x >= 0 && x <= 1 && y >= 0 && y <= 1 && z >= 0 && z <= 1) {
            best[0] = x, best[1] = y, best[2] = z, best[3] = wi;
            found = true;
            break;
        }
        const Real dist_sq = (x - Real(0.5)) * (x - Real(0.5)) + (y - Real(0.5)) * (y - Real(0.5)) +
                             (z - Real(0.5)) * (z - Real(0.5));
        if (dist_sq < best_distance_sq) {
            best[0] = x, best[1] = y, best[2] = z, best[3] = wi;
            best_distance_sq = dist_sq;
            found = true;
        }
    }
    bool fallback = true;
    if (found) {
        const Vec3 reprojected =
            (a + na * best[3]) * best[0] + (b + nb * best[3]) * best[1] + (c + nc * best[3]) * best[2];
        const D3 error = sub(d3(point), d3(reprojected));
        fallback = !(sqrt_d(dot(error, error)) <= double(kKindaSmallNumber));
    }
    if (fallback) {
        bary_and_dist(a, b, c, point, out);
        return;
    }
    for (int k = 0; k < 4; ++k) out[k] = best[k];
}

// ---- exact N-nearest triangle search ------------------------------------------

struct Candidate {
    double distance_sq;
    int32_t triangle;
};

struct Node {
    Vec3 min, max;
    int32_t first;  // leaf: first entry in order; inner: left child (right = left + 1)
    int32_t count;  // leaf: > 0; inner: 0
};

struct TriangleTree {
    View<const Vec3> positions;
    View<const Tri> triangles;
    Array<Node> nodes;
    Array<int32_t> order;

    bool build(Host host)
    {
        nodes.init(host, AGES_MEM_TEMP);
        order.init(host, AGES_MEM_TEMP);
        Array<Vec3> centroids(host, AGES_MEM_TEMP);
        Array<int32_t> pending(host, AGES_MEM_TEMP);
        if (!order.resize(uint32_t(triangles.count)) || !centroids.resize(uint32_t(triangles.count))) return false;
        for (int32_t i = 0; i < triangles.count; ++i) {
            order[uint32_t(i)] = i;
            const Tri& t = triangles[i];
            centroids[uint32_t(i)] = (positions[t.v[0]] + positions[t.v[1]] + positions[t.v[2]]) * (Real(1) / 3);
        }
        Node root;
        root.first = 0;
        root.count = triangles.count;
        if (!nodes.push(root) || !pending.push(0)) return false;
        while (!pending.empty()) {
            const int32_t index = pending.back();
            pending.pop();
            const int32_t first = nodes[uint32_t(index)].first, count = nodes[uint32_t(index)].count;
            AABB3 box = {positions[triangles[order[uint32_t(first)]].v[0]], positions[triangles[order[uint32_t(first)]].v[0]]};
            Vec3 low = centroids[uint32_t(order[uint32_t(first)])], high = low;
            for (int32_t i = first; i < first + count; ++i) {
                const Tri& t = triangles[order[uint32_t(i)]];
                for (int c = 0; c < 3; ++c) {
                    const Vec3& p = positions[t.v[c]];
                    for (int a = 0; a < 3; ++a) {
                        if (p[a] < box.min[a]) box.min[a] = p[a];
                        if (p[a] > box.max[a]) box.max[a] = p[a];
                    }
                }
                const Vec3& m = centroids[uint32_t(order[uint32_t(i)])];
                for (int a = 0; a < 3; ++a) {
                    if (m[a] < low[a]) low[a] = m[a];
                    if (m[a] > high[a]) high[a] = m[a];
                }
            }
            nodes[uint32_t(index)].min = box.min;
            nodes[uint32_t(index)].max = box.max;
            if (count <= 8) continue;
            const Vec3 size = high - low;
            const int axis = size[0] >= size[1] && size[0] >= size[2] ? 0 : (size[1] >= size[2] ? 1 : 2);
            sort(order.data() + first, uint32_t(count), [&](int32_t x, int32_t y) {
                const Real cx = centroids[uint32_t(x)][axis], cy = centroids[uint32_t(y)][axis];
                return cx != cy ? cx < cy : x < y;
            });
            const int32_t half = count / 2;
            const int32_t child = int32_t(nodes.size());
            Node left, right;
            left.first = first, left.count = half;
            right.first = first + half, right.count = count - half;
            if (!nodes.push(left) || !nodes.push(right)) return false;
            nodes[uint32_t(index)].first = child;
            nodes[uint32_t(index)].count = 0;
            if (!pending.push(child) || !pending.push(child + 1)) return false;
        }
        return true;
    }

    static double box_distance_sq(const Node& n, const D3& p)
    {
        const double q[3] = {p.x, p.y, p.z};
        double sum = 0;
        for (int a = 0; a < 3; ++a) {
            const double lo = n.min[a], hi = n.max[a];
            const double d = q[a] < lo ? lo - q[a] : (q[a] > hi ? q[a] - hi : 0);
            sum += d * d;
        }
        return sum;
    }

    // The `n` closest triangles, nearest first (ties: lower index). Returns how many.
    int32_t nearest(const Vec3& point, Candidate* best, int32_t n) const
    {
        const D3 p = d3(point);
        int32_t found = 0;
        int32_t stack[128];  // median splits: depth <= 32
        int32_t top = 0;
        stack[top++] = 0;
        while (top > 0) {
            const Node& node = nodes[uint32_t(stack[--top])];
            if (found == n && box_distance_sq(node, p) > best[n - 1].distance_sq * (1 + 1.e-9)) continue;
            if (node.count == 0) {
                const double a = box_distance_sq(nodes[uint32_t(node.first)], p);
                const double b = box_distance_sq(nodes[uint32_t(node.first + 1)], p);
                stack[top++] = a <= b ? node.first + 1 : node.first;
                stack[top++] = a <= b ? node.first : node.first + 1;  // nearer child popped first
                continue;
            }
            for (int32_t i = node.first; i < node.first + node.count; ++i) {
                const int32_t tri = order[uint32_t(i)];
                const Tri& t = triangles[tri];
                const D3 away =
                    sub(closest_on_triangle(p, d3(positions[t.v[0]]), d3(positions[t.v[1]]), d3(positions[t.v[2]])), p);
                const double d = dot(away, away);
                int32_t at = found;
                while (at > 0 && (d < best[at - 1].distance_sq || (d == best[at - 1].distance_sq && tri < best[at - 1].triangle))) --at;
                if (at >= n) continue;
                if (found < n) ++found;
                for (int32_t k = found - 1; k > at; --k) best[k] = best[k - 1];
                best[at].distance_sq = d;
                best[at].triangle = tri;
            }
        }
        return found;
    }
};

// ---- per vertex ----------------------------------------------------------------

struct Embed {
    View<const Vec3> render_positions;
    View<const Vec3> render_normals;
    View<const Vec4> render_tangents;
    View<const Vec3> sim_positions;
    const Vec3* sim_normals;
    View<const Tri> sim_triangles;
    const TriangleTree* tree;
    Real kernel_max_distance;
    MeshToMeshVertData* out;
    uint32_t failed;
};

// TVector::FindBestAxisVectors (first axis), used when there are no tangents.
Vec3 any_tangent(const Vec3& n)
{
    const Real ax = n.x < 0 ? -n.x : n.x, ay = n.y < 0 ? -n.y : n.y, az = n.z < 0 ? -n.z : n.z;  // AGES-AXIS-OK: magnitudes
    const Vec3 seed = (az > ax && az > ay) ? Vec3(1, 0, 0) : Vec3(0, 0, 1);  // AGES-AXIS-OK: arbitrary tangent basis
    return (seed - n * Vec3::dot(seed, n)).get_safe_normal();
}

Vec3 vertex_tangent(const Embed& e, int32_t v)
{
    if (e.render_tangents.count) return Vec3(e.render_tangents[v].x, e.render_tangents[v].y, e.render_tangents[v].z);
    return any_tangent(e.render_normals[v]);
}

// One influence on `triangle`. False for a degenerate triangle.
bool embed_vertex(const Embed& e, int32_t v, int32_t triangle, MeshToMeshVertData& out)
{
    const Tri& t = e.sim_triangles[triangle];
    const Vec3 a = e.sim_positions[t.v[0]], b = e.sim_positions[t.v[1]], c = e.sim_positions[t.v[2]];
    const Vec3 na = e.sim_normals[t.v[0]], nb = e.sim_normals[t.v[1]], nc = e.sim_normals[t.v[2]];
    if (Vec3::cross(b - a, c - a).size_squared() < kSmallNumber) return false;
    const Vec3 p = e.render_positions[v];
    bary_and_dist_with_normals(a, b, c, na, nb, nc, p, out.position_bary_and_dist);
    bary_and_dist_with_normals(a, b, c, na, nb, nc, p + e.render_normals[v], out.normal_bary_and_dist);
    bary_and_dist_with_normals(a, b, c, na, nb, nc, p + vertex_tangent(e, v), out.tangent_bary_and_dist);
    for (int k = 0; k < 3; ++k) out.source_mesh_vert_indices[k] = uint16_t(t.v[k]);
    out.source_mesh_vert_indices[3] = 0;
    return true;
}

void embed_single(const Embed& e, int32_t v, MeshToMeshVertData& out, bool* ok)
{
    Candidate best = {};
    if (e.tree->nearest(e.render_positions[v], &best, 1) != 1 || !embed_vertex(e, v, best.triangle, out)) *ok = false;
    out.weight = 1;
}

// (1 - r^2)^3 falloff.
Real kernel(Real distance, Real max_distance)
{
    if (max_distance == 0) return 0;
    Real r = distance / max_distance;
    r = r < 0 ? 0 : (r > 1 ? 1 : r);
    const Real k = Real(1) - r * r;
    return k * k * k;
}

void embed_multiple(const Embed& e, int32_t v, MeshToMeshVertData* out, bool* ok)
{
    Candidate best[kInfluences] = {};
    const int32_t found = e.tree->nearest(e.render_positions[v], best, kInfluences);
    Real sum = 0;
    for (int32_t j = 0; j < kInfluences; ++j) {
        MeshToMeshVertData& d = out[j];
        if (j >= found) {
            d.weight = 0;
            d.source_mesh_vert_indices[3] = 0xFFFF;
            continue;
        }
        if (!embed_vertex(e, v, best[j].triangle, d)) {
            *ok = false;
            return;
        }
        d.weight = kernel(Real(sqrt_d(best[j].distance_sq)), e.kernel_max_distance);
        sum += d.weight;
    }
    if (sum > 0)
        for (int32_t j = 0; j < kInfluences; ++j) out[j].weight /= sum;

    // FixZeroWeightVertices: outside every kernel, use the nearest triangle alone.
    Real kept = 0;
    for (int32_t j = 0; j < kInfluences; ++j)
        if (out[j].source_mesh_vert_indices[3] < 0xFFFF) kept += out[j].weight;
    if (kept < kKindaSmallNumber) {
        const uint16_t flag = out[0].source_mesh_vert_indices[3];
        embed_single(e, v, out[0], ok);
        out[0].source_mesh_vert_indices[3] = flag;
        for (int32_t j = 1; j < kInfluences; ++j) {
            out[j].source_mesh_vert_indices[3] = 0xFFFF;
            out[j].weight = 0;
        }
    }
}

void embed_chunk(void* user, uint32_t, uint32_t begin, uint32_t end, uint32_t)
{
    Embed& e = *static_cast<Embed*>(user);
    bool ok = true;
    for (uint32_t v = begin; v < end; ++v) {
        if (e.kernel_max_distance > 0)
            embed_multiple(e, int32_t(v), e.out + v * kInfluences, &ok);
        else
            embed_single(e, int32_t(v), e.out[v], &ok);
    }
    if (!ok) __atomic_store_n(&e.failed, 1u, __ATOMIC_RELAXED);
}

// 5.9 ComputeVertexContributions: source_mesh_vert_indices[3] = skinned share.
void compute_vertex_contributions(MeshToMeshVertData* data, uint64_t count, View<const Real> max_distances,
                                  bool smooth, bool multiple)
{
    for (uint64_t i = 0; i < count; ++i) {
        MeshToMeshVertData& d = data[i];
        if (!max_distances.count) {  // no map: the cloth mesh overrides everything
            d.source_mesh_vert_indices[3] = 0;
            continue;
        }
        bool fixed[3];
        for (int k = 0; k < 3; ++k) {
            const int32_t index = d.source_mesh_vert_indices[k];
            fixed[k] = index < max_distances.count && max_distances[index] <= kKinematicDistance;
        }
        if ((fixed[0] && fixed[1] && fixed[2]) || (multiple && d.weight == 0)) {
            d.source_mesh_vert_indices[3] = 0xFFFF;
        } else if ((!fixed[0] && !fixed[1] && !fixed[2]) || !smooth) {
            d.source_mesh_vert_indices[3] = 0;
        } else {
            Real alpha = (fixed[0] ? d.position_bary_and_dist[0] : 0) + (fixed[1] ? d.position_bary_and_dist[1] : 0) +
                         (fixed[2] ? d.position_bary_and_dist[2] : 0);
            alpha = alpha < 0 ? 0 : (alpha > 1 ? 1 : alpha);
            d.source_mesh_vert_indices[3] = uint16_t(alpha * Real(0xFFFF));
        }
    }
}

}  // namespace

// Writes render_positions.count * (kernel path ? 5 : 1) entries (padding 0) and
// returns that number, or -1 on bad input, a degenerate triangle or no memory.
// Empty sim_normals are computed from the triangles.
int32_t generate_mesh_to_mesh_vert_data(HostAllocator& alloc, View<const Vec3> render_positions,
                                        View<const Vec3> render_normals, View<const Vec4> render_tangents,
                                        View<const Vec3> sim_positions, View<const Vec3> sim_normals,
                                        View<const Tri> sim_triangles, View<const Real> max_distances,
                                        uint32_t smooth_transitions, uint32_t multiple_influences,
                                        Real kernel_max_distance, MeshToMeshVertData* out_mapping)
{
    if (!sim_triangles.count || !render_positions.count) return 0;
    if (render_normals.count != render_positions.count || sim_positions.count > 0x10000) return -1;
    const Host host(alloc.host);
    const bool multiple = multiple_influences && kernel_max_distance > 0;
    const uint64_t entries = uint64_t(render_positions.count) * (multiple ? kInfluences : 1);
    if (entries > 0x7FFFFFFF) return -1;

    Array<Vec3> computed(host, AGES_MEM_TEMP);
    const Vec3* normals = sim_normals.data;
    if (sim_normals.count != sim_positions.count) {
        if (!computed.resize(uint32_t(sim_positions.count))) return -1;
        for (int32_t i = 0; i < sim_triangles.count; ++i) {
            const Tri& t = sim_triangles[i];
            const Vec3 n = face_normal(sim_positions[t.v[0]], sim_positions[t.v[1]], sim_positions[t.v[2]]);
            for (int k = 0; k < 3; ++k) computed[uint32_t(t.v[k])] += n;
        }
        for (Vec3& n : computed) n = n.get_safe_normal();
        normals = computed.data();
    }

    TriangleTree tree;
    tree.positions = sim_positions;
    tree.triangles = sim_triangles;
    if (!tree.build(host)) return -1;

    for (uint64_t i = 0; i < entries; ++i) out_mapping[i] = MeshToMeshVertData{};
    Embed e = {render_positions, render_normals, render_tangents, sim_positions, normals,
               sim_triangles,    &tree,          multiple ? kernel_max_distance : 0, out_mapping, 0};
    const Parallel par = {alloc.host, 1, 128};
    parallel_chunks(par, uint32_t(render_positions.count), 64, embed_chunk, &e);
    if (e.failed) return -1;

    // 5.9 calls this only with a max-distance map; without one the share stays 0
    // (missing influences keep 0xFFFF and weigh nothing).
    if (max_distances.count)
        compute_vertex_contributions(out_mapping, entries, max_distances, smooth_transitions != 0, multiple);
    return int32_t(entries);
}

}  // namespace cloth
}  // namespace ages
