// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/PBDStiffness.h, PBDWeightMap.h, PBDSpringConstraints*.h, XPBDSpringConstraints.h, SoftsSpring.h,
//   PBDAxialSpringConstraints*.h, XPBDAxialSpringConstraints.h, XPBDBendingConstraints.cpp, PBDLongRangeConstraints*.h, PBDSphericalConstraint.h, PBDAnimDriveConstraint.h,
//   PerParticleDampVelocity.h, VelocityField.h and their .cpp files;
//   Engine/Plugins/ChaosCloth/Source/ChaosCloth/Private/ChaosCloth/ChaosClothConstraints.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/constraints/constraints.hpp"

#include "ages/core/dmath.hpp"

#include "epic/core/coloring.hpp"

#include "cmath.hpp"

namespace ages {
namespace cloth {

namespace {

constexpr Real kParameterFitBase = 1000;      // DefaultParameterFitBase
constexpr Real kParameterFrequency = 120;     // 60 Hz at 2 iterations
constexpr Real kMaxXPBDStiffness = 1.e9f;          // springs
constexpr Real kMaxXPBDElementStiffness = 1.e7f;   // area and bending elements
constexpr Real kMinXPBDAreaStiffness = 1.e-4f;
constexpr Real kQuarter = 0.25f;
constexpr Real kPressureScale = 0.01f;       // 5.9: Pressure / WorldScale (kg/m s^2 -> kg/cm s^2)

Real clampr(Real v, Real lo, Real hi) { return v < lo ? lo : (v > hi ? hi : v); }

Real pbd_stiffness(Real value, Real exponent)
{
    if (value <= Real(1.e-8)) return 0;
    if (value >= Real(1 - 1.e-8)) return 1;
    const Real fit = (expf_d(logf_d(kParameterFitBase) * value) - 1) / (kParameterFitBase - 1);
    return 1 - expf_d(logf_d(1 - fit) * exponent);
}

Real table_value(const ages_cloth_weighted& w, int32_t i, bool mapped, Real lo, Real hi)
{
    const Real low = clampr(w.low, lo, hi);
    const Real high = clampr(w.high, lo, hi);
    return mapped ? low + Real(i) / Real(kTableSize - 1) * (high - low) : low;
}
Table pbd_table(const ages_cloth_weighted& w, const WeightIndices& idx, Real dt, int32_t iterations)
{
    Table t;
    const Real exponent = dt * kParameterFrequency / Real(iterations);
    for (int32_t i = 0; i < kTableSize; ++i)
        t.v[i] = pbd_stiffness(table_value(w, i, idx.idx.size() != 0, 0, 1), exponent);
    return t;
}
Table linear_table(const ages_cloth_weighted& w, const WeightIndices& idx, Real lo, Real hi)
{
    Table t;
    for (int32_t i = 0; i < kTableSize; ++i) t.v[i] = table_value(w, i, idx.idx.size() != 0, lo, hi);
    return t;
}

// FPBDWeightMap: one index per element, from the mean of its particles' clamped multipliers.
bool make_weights(View<const Real> map, const int32_t* elements, int32_t count, int32_t arity, WeightIndices& out)
{
    out.idx.clear();
    if (!map.count || !count) return true;
    if (!out.idx.resize(uint32_t(count))) return false;
    for (int32_t i = 0; i < count; ++i) {
        Real w = 0;
        for (int32_t k = 0; k < arity; ++k) w += clampr(map[elements ? elements[i * arity + k] : i], 0, 1);
        out.idx[uint32_t(i)] = uint8_t(w / Real(arity) * Real(kTableSize - 1));
    }
    return true;
}

bool build_springs(Host host, const LodView& lod, const Array<int32_t>& input, View<const Real> map, SpringSet& out)
{
    const int32_t n = int32_t(input.size() / 2);
    Coloring colors;
    colors.init(host);
    if (!compute_graph_coloring(host, input.data(), n, 2, lod.particle_count, lod.inv_mass.data, colors)) return false;
    if (!out.pairs.resize(uint32_t(n) * 2) || !out.dists.resize(uint32_t(n)) || !out.lambdas.resize(uint32_t(n))) return false;
    out.offsets.clear();
    if (!out.offsets.append(colors.offsets.data(), colors.offsets.size())) return false;
    for (int32_t i = 0; i < n; ++i) {
        const int32_t src = colors.order[uint32_t(i)];
        const int32_t a = input[uint32_t(src) * 2], b = input[uint32_t(src) * 2 + 1];
        out.pairs[uint32_t(i) * 2] = a;
        out.pairs[uint32_t(i) * 2 + 1] = b;
        out.dists[uint32_t(i)] = (lod.positions[a] - lod.positions[b]).size();
    }
    return make_weights(map, out.pairs.data(), n, 2, out.weights);
}

// Unique edges of the triangles in first-seen order; edges with both ends kinematic are dropped.
bool unique_edges(Host host, const LodView& lod, Array<int32_t>& out)
{
    const uint32_t corners = uint32_t(lod.mesh.elements.count) * 3;
    uint32_t cap = 16;
    while (cap < corners * 2) cap *= 2;
    Array<uint64_t> set(host, AGES_MEM_TEMP);
    if (!set.resize(cap)) return false;
    for (uint32_t i = 0; i < cap; ++i) set[i] = 0;
    for (int32_t t = 0; t < lod.mesh.elements.count; ++t) {
        const Tri& tri = lod.mesh.elements[t];
        for (int32_t e = 0; e < 3; ++e) {
            int32_t a = tri.v[e], b = tri.v[(e + 1) % 3];
            if (a == b || (lod.inv_mass[a] == 0 && lod.inv_mass[b] == 0)) continue;
            if (a > b) { const int32_t s = a; a = b; b = s; }
            const uint64_t key = (uint64_t(uint32_t(a)) << 32) | uint32_t(b);   // b > 0, so never 0
            uint32_t h = uint32_t((key * 0x9E3779B97F4A7C15ull) >> 32) & (cap - 1);
            while (set[h] && set[h] != key) h = (h + 1) & (cap - 1);
            if (set[h]) continue;
            set[h] = key;
            if (!out.push(a) || !out.push(b)) return false;
        }
    }
    return true;
}

Real find_bary(const LodView& lod, int32_t i1, int32_t i2, int32_t i3)
{
    const Vec3 p32 = lod.positions[i3] - lod.positions[i2];
    const Real len = p32.size_squared();
    return len > 0 ? clampr(Vec3::dot(p32, lod.positions[i3] - lod.positions[i1]) / len, 0, 1) : Real(0.5);
}
Real absr(Real v) { return v < 0 ? -v : v; }

bool build_area(Host host, const LodView& lod, View<const Real> map, AreaSet& out)
{
    Array<int32_t> tris(host, AGES_MEM_TEMP);
    Array<Real> barys(host, AGES_MEM_TEMP);
    for (int32_t t = 0; t < lod.mesh.elements.count; ++t) {
        int32_t i[3] = {lod.mesh.elements[t].v[0], lod.mesh.elements[t].v[1], lod.mesh.elements[t].v[2]};
        if (i[0] == i[1] || i[1] == i[2] || i[0] == i[2]) continue;
        if (lod.inv_mass[i[0]] == 0 && lod.inv_mass[i[1]] == 0 && lod.inv_mass[i[2]] == 0) continue;
        for (int a = 0; a < 2; ++a)
            for (int b = 0; b < 2 - a; ++b)
                if (i[b] > i[b + 1]) { const int32_t s = i[b]; i[b] = i[b + 1]; i[b + 1] = s; }
        const Real b1 = find_bary(lod, i[0], i[1], i[2]);
        const Real b2 = find_bary(lod, i[1], i[2], i[0]);
        const Real b3 = find_bary(lod, i[2], i[0], i[1]);
        Real bary = b1;
        int32_t first = 0;
        if (absr(b3 - 0.5f) < absr(b2 - 0.5f) && absr(b3 - 0.5f) < absr(b1 - 0.5f)) { first = 2; bary = b3; }
        else if (absr(b2 - 0.5f) < absr(b1 - 0.5f) && absr(b2 - 0.5f) < absr(b3 - 0.5f)) { first = 1; bary = b2; }
        const int32_t c0 = i[first], c1 = i[(first + 1) % 3], c2 = i[(first + 2) % 3];
        if (lod.inv_mass[c2] * (1 - bary) + lod.inv_mass[c1] * bary + lod.inv_mass[c0] < kSmallNumber) continue;
        if (!tris.push(c0) || !tris.push(c1) || !tris.push(c2) || !barys.push(bary)) return false;
    }
    const int32_t n = int32_t(barys.size());
    Coloring colors;
    colors.init(host);
    if (!compute_graph_coloring(host, tris.data(), n, 3, lod.particle_count, lod.inv_mass.data, colors)) return false;
    if (!out.tris.resize(uint32_t(n) * 3) || !out.barys.resize(uint32_t(n)) || !out.dists.resize(uint32_t(n))
        || !out.lambdas.resize(uint32_t(n)))
        return false;
    out.offsets.clear();
    if (!out.offsets.append(colors.offsets.data(), colors.offsets.size())) return false;
    for (int32_t k = 0; k < n; ++k) {
        const uint32_t src = uint32_t(colors.order[uint32_t(k)]);
        int32_t* c = &out.tris[uint32_t(k) * 3];
        for (int j = 0; j < 3; ++j) c[j] = tris[src * 3 + uint32_t(j)];
        const Real bary = barys[src];
        out.barys[uint32_t(k)] = bary;
        const Vec3 base = (lod.positions[c[1]] - lod.positions[c[2]]) * bary + lod.positions[c[2]];
        out.dists[uint32_t(k)] = (lod.positions[c[0]] - base).size();
    }
    return make_weights(map, out.tris.data(), n, 3, out.weights);
}

// Dihedral angle of the two triangles around the shared edge (p1, p2); 0 when flat.
Real calc_angle(const Vec3& p1, const Vec3& p2, const Vec3& p3, const Vec3& p4)
{
    const Vec3 n1 = Vec3::cross(p1 - p3, p2 - p3).get_safe_normal();
    const Vec3 n2 = Vec3::cross(p2 - p4, p1 - p4).get_safe_normal();
    const Vec3 edge = (p2 - p1).get_safe_normal();
    const Real cos_phi = clampr(Vec3::dot(n1, n2), -1, 1);
    const Real sin_phi = clampr(Vec3::dot(Vec3::cross(n2, n1), edge), -1, 1);
    return dmath::atan2(sin_phi, cos_phi);
}

bool build_bending_elements(Host host, const LodView& lod, const ages_cloth_config& cfg, BendingSet& out)
{
    Array<int32_t> quads(host, AGES_MEM_TEMP);
    for (int32_t i = 0; i + 3 < lod.mesh.bending_elements.count; i += 4) {
        const int32_t* q = lod.mesh.bending_elements.data + i;
        if (lod.inv_mass[q[0]] == 0 && lod.inv_mass[q[1]] == 0 && lod.inv_mass[q[2]] == 0 && lod.inv_mass[q[3]] == 0)
            continue;
        if (!quads.append(q, 4)) return false;
    }
    const int32_t n = int32_t(quads.size() / 4);
    Coloring colors;
    colors.init(host);
    if (!compute_graph_coloring(host, quads.data(), n, 4, lod.particle_count, lod.inv_mass.data, colors)) return false;
    if (!out.quads.resize(uint32_t(n) * 4) || !out.rest.resize(uint32_t(n)) || !out.rest_sin.resize(uint32_t(n)) || !out.rest_cos.resize(uint32_t(n)) || !out.buckle_cos.resize(uint32_t(n)) || !out.buckled.resize(uint32_t(n))
        || !out.lambdas.resize(uint32_t(n)))
        return false;
    out.buckle_ratio = -1;
    out.offsets.clear();
    if (!out.offsets.append(colors.offsets.data(), colors.offsets.size())) return false;
    const View<const Real> flatness = lod.map(AGES_CLOTH_MAP_FLATNESS_RATIO);
    for (int32_t k = 0; k < n; ++k) {
        const uint32_t src = uint32_t(colors.order[uint32_t(k)]);
        int32_t* q = &out.quads[uint32_t(k) * 4];
        for (int j = 0; j < 4; ++j) q[j] = quads[src * 4 + uint32_t(j)];
        Real flat = cfg.flatness_ratio.low;
        if (flatness.count == lod.particle_count)
            flat += (cfg.flatness_ratio.high - cfg.flatness_ratio.low) * (flatness[q[0]] + flatness[q[1]]) * Real(0.5);
        const Real angle = calc_angle(lod.positions[q[0]], lod.positions[q[1]], lod.positions[q[2]], lod.positions[q[3]]);
        out.rest[uint32_t(k)] = clampr((1 - clampr(flat, 0, 1)) * angle, -kPi, kPi);
        dmath::sincos(out.rest[uint32_t(k)], &out.rest_sin[uint32_t(k)], &out.rest_cos[uint32_t(k)]);
    }
    return make_weights(lod.map(AGES_CLOTH_MAP_BENDING_STIFFNESS), out.quads.data(), n, 4, out.stiffness)
        && make_weights(lod.map(AGES_CLOTH_MAP_BUCKLING_STIFFNESS), out.quads.data(), n, 4, out.buckling_stiffness);
}

Vec3 safe_divide(const Vec3& v, Real d) { return d > kSmallNumber ? v / d : Vec3(0); }

// Runs one colour after another; the constraints of a colour share no dynamic particle.
template <class Body>
void for_colours(const Array<int32_t>& offsets, const Parallel& par, const Body& body)
{
    for (uint32_t c = 0; c + 1 < offsets.size(); ++c) {
        struct Ctx { const Body* body; int32_t first; } ctx = {&body, offsets[c]};
        parallel_chunks(par, uint32_t(offsets[c + 1] - offsets[c]), uint32_t(kParallelConstraintCount),
                        [](void* user, uint32_t, uint32_t begin, uint32_t end, uint32_t) {
                            const Ctx& x = *static_cast<const Ctx*>(user);
                            for (uint32_t i = begin; i < end; ++i) (*x.body)(x.first + int32_t(i));
                        }, &ctx);
    }
}

void springs_apply(SpringSet& s, const ages_cloth_weighted& w, bool xpbd, ParticlesRange& p, const Parallel& par, Real dt,
                   int32_t iterations)
{
    if (!s.count()) return;
    const Table t = xpbd ? linear_table(w, s.weights, 0, kMaxXPBDStiffness) : pbd_table(w, s.weights, dt, iterations);
    const uint8_t* off = s.off.size() ? s.off.data() : nullptr;   // AGES: torn constraints
    for_colours(s.offsets, par, [&](int32_t c) {
        if (off && off[c]) return;
        const int32_t i1 = s.pairs[uint32_t(c) * 2], i2 = s.pairs[uint32_t(c) * 2 + 1];
        const Real w1 = p.inv_m[i1], w2 = p.inv_m[i2];
        const Real sum = w1 + w2;
        if (sum == 0) return;
        Vec3 dir = p.p_inv_m[i1].p - p.p_inv_m[i2].p;
        const Real dist = dir.safe_normalize();
        const Real offset = dist - s.dists[uint32_t(c)];
        const Real k = t.at(s.weights, c);
        if (xpbd) {
            const Real alpha_inv = k * dt * dt;
            Real& lambda = s.lambdas[uint32_t(c)];
            const Real dl = (-alpha_inv * offset - lambda) / (alpha_inv * sum + 1);
            lambda += dl;
            p.p_inv_m[i1].p += dir * (dl * w1);
            p.p_inv_m[i2].p -= dir * (dl * w2);
        } else {
            const Vec3 delta = dir * (k * offset / sum);
            p.p_inv_m[i1].p -= delta * w1;
            p.p_inv_m[i2].p += delta * w2;
        }
    });
}

// FPBDAreaSpringConstraints, and FXPBDAreaSpringConstraints when xpbd.
void area_apply(AreaSet& a, const ages_cloth_weighted& w, bool xpbd, ParticlesRange& p, const Parallel& par, Real dt,
                int32_t iterations)
{
    if (!a.count()) return;
    const Table t = xpbd ? linear_table(w, a.weights, 0, kMaxXPBDElementStiffness) : pbd_table(w, a.weights, dt, iterations);
    const uint8_t* off = a.off.size() ? a.off.data() : nullptr;   // AGES: torn constraints
    for_colours(a.offsets, par, [&](int32_t c) {
        if (off && off[c]) return;
        const int32_t i1 = a.tris[uint32_t(c) * 3], i2 = a.tris[uint32_t(c) * 3 + 1], i3 = a.tris[uint32_t(c) * 3 + 2];
        const Real bary = a.barys[uint32_t(c)];
        const Real pinv = p.inv_m[i3] * (1 - bary) + p.inv_m[i2] * bary;
        if (p.inv_m[i1] == 0 && pinv == 0) return;
        const Vec3 diff = p.p_inv_m[i1].p - ((p.p_inv_m[i2].p - p.p_inv_m[i3].p) * bary + p.p_inv_m[i3].p);
        const Real dist = diff.size();
        if (dist <= kSmallNumber) return;
        const Real offset = dist - a.dists[uint32_t(c)];
        const Real k = t.at(a.weights, c);
        Real scale;
        if (xpbd) {
            if (k < kMinXPBDAreaStiffness) return;
            const Real alpha = 1 / (k * dt * dt);
            Real& lambda = a.lambdas[uint32_t(c)];
            scale = (offset - alpha * lambda) / (pinv + p.inv_m[i1] + alpha);
            lambda += scale;
        } else {
            scale = offset * k / (pinv + p.inv_m[i1]);
        }
        const Vec3 delta = diff / dist * scale;
        const Real mult = 2 / ((bary > 1 - bary ? bary : 1 - bary) + 1);
        if (p.inv_m[i1] > 0) p.p_inv_m[i1].p -= delta * (mult * p.inv_m[i1]);
        if (p.inv_m[i2] > 0) p.p_inv_m[i2].p += delta * (mult * p.inv_m[i2] * bary);
        if (p.inv_m[i3] > 0) p.p_inv_m[i3].p += delta * (mult * p.inv_m[i3] * (1 - bary));
    });
}

// FPBDBendingConstraints, and FXPBDBendingConstraints (no damping term: the config has
// no bending damping ratio) when xpbd.
void elements_apply(BendingSet& b, const ages_cloth_config& cfg, bool xpbd, ParticlesRange& p, const Parallel& par, Real dt,
                    int32_t iterations)
{
    if (!b.count()) return;
    const Table stiffness = xpbd ? linear_table(cfg.bending_stiffness, b.stiffness, 0, kMaxXPBDElementStiffness)
                                 : pbd_table(cfg.bending_stiffness, b.stiffness, dt, iterations);
    const Table buckled = xpbd ? linear_table(cfg.buckling_stiffness, b.buckling_stiffness, 0, kMaxXPBDElementStiffness)
                               : pbd_table(cfg.buckling_stiffness, b.buckling_stiffness, dt, iterations);
    const uint8_t* off = b.off.size() ? b.off.data() : nullptr;   // AGES: torn constraints
    for_colours(b.offsets, par, [&](int32_t c) {
        if (off && off[c]) return;
        const int32_t* q = b.quads.data() + c * 4;
        const Vec3 p1 = p.p_inv_m[q[0]].p, p2 = p.p_inv_m[q[1]].p, p3 = p.p_inv_m[q[2]].p, p4 = p.p_inv_m[q[3]].p;
        const Vec3 edge = (p2 - p1).get_safe_normal();
        const Vec3 c1 = Vec3::cross(p1 - p3, p2 - p3), c2 = Vec3::cross(p2 - p4, p1 - p4);
        const Real len1 = c1.size(), len2 = c2.size();
        const Vec3 n1 = safe_divide(c1, len1), n2 = safe_divide(c2, len2);
        const Real cos_phi = clampr(Vec3::dot(n1, n2), -1, 1);
        const Real sin_phi = clampr(Vec3::dot(Vec3::cross(n2, n1), edge), -1, 1);
        const Vec3 d1 = safe_divide(Vec3::cross(edge, n2) * cos_phi - n2 * sin_phi, len1);
        const Vec3 d2 = safe_divide(Vec3::cross(n1, edge) * cos_phi - n1 * sin_phi, len2);
        const Vec3 d13 = Vec3::cross(p2 - p3, d1), d23 = Vec3::cross(d1, p1 - p3);
        const Vec3 d24 = Vec3::cross(p1 - p4, d2), d14 = Vec3::cross(d2, p2 - p4);
        const Vec3 grad[4] = {d13 + d14, d23 + d24, -d13 - d23, -d14 - d24};
        Real denom = 0;
        for (int j = 0; j < 4; ++j) denom += p.inv_m[q[j]] * grad[j].size_squared();
        if (!(denom > kSmallNumber)) return;
        const Real k = b.buckled[uint32_t(c)] ? buckled.at(b.buckling_stiffness, c) : stiffness.at(b.stiffness, c);
        // The angle error from the sin and cos already computed above: near the rest angle the difference is
        // small and asin's series replaces atan2; a large difference (a flipped fold) keeps the exact path.
        const Real rs = b.rest_sin[uint32_t(c)], rc = b.rest_cos[uint32_t(c)];
        const Real sin_d = sin_phi * rc - cos_phi * rs, cos_d = cos_phi * rc + sin_phi * rs;
        Real error;
        if (cos_d >= Real(0.8)) {
            const Real x2 = sin_d * sin_d;
            error = sin_d * (1 + x2 * (Real(1) / 6 + x2 * (Real(0.075) + x2 * (Real(5) / 112))));
        } else {
            error = dmath::atan2(sin_phi, cos_phi) - b.rest[uint32_t(c)];
        }
        Real s;
        if (xpbd) {
            const Real alpha_inv = k * dt * dt;
            Real& lambda = b.lambdas[uint32_t(c)];
            s = (-alpha_inv * error - lambda) / (alpha_inv * denom + 1);
            lambda += s;
        } else {
            const Real limit = kPi * Real(0.25);   // SingleStepAngleLimit
            s = -clampr(k * error, -limit, limit) / denom;
        }
        for (int j = 0; j < 4; ++j) p.p_inv_m[q[j]].p += grad[j] * (s * p.inv_m[q[j]]);
    });
}

// FPBDSphericalConstraint: the max-distance map holds the radius.
void max_distance_apply(View<const Real> radius, ParticlesRange& p)
{
    if (radius.count != p.size) return;
    for (int32_t i = 0; i < p.size; ++i) {
        if (p.inv_m[i] == 0) continue;
        const Real r = radius[i];
        const Vec3 center = p.interpolated_animation_positions[i];
        const Vec3 d = p.p_inv_m[i].p - center;
        const Real d2 = d.size_squared();
        if (d2 > r * r + kSmallNumber) p.p_inv_m[i].p = center + d * (r / d.size());
    }
}

// FPBDSphericalBackstopConstraint. The legacy offset distance already includes the
// radius; otherwise the radius is added to it.
void backstop_apply(View<const Real> radius, View<const Real> distance, bool legacy, ParticlesRange& p)
{
    if (radius.count != p.size) return;
    for (int32_t i = 0; i < p.size; ++i) {
        if (p.inv_m[i] == 0) continue;
        const Vec3 anim = p.interpolated_animation_positions[i];
        const Vec3 n = p.interpolated_animation_normals[i];
        const Real offset = distance.count == p.size ? distance[i] : Real(0);
        const Real r = radius[i];
        const Vec3 center = anim - n * (legacy ? offset : r + offset);
        const Vec3 d = p.p_inv_m[i].p - center;
        const Real d2 = d.size_squared();
        if (d2 < kSmallNumber) p.p_inv_m[i].p = anim - n * (legacy ? offset - r : offset);
        else if (d2 < r * r) p.p_inv_m[i].p = center + d * (r / d.size());
    }
}

void anim_drive_apply(const ClothConstraints& c, const ages_cloth_config& cfg, ParticlesRange& p, Real dt, int32_t iterations)
{
    if (cfg.anim_drive_stiffness.low <= 0 && (cfg.anim_drive_stiffness.high <= 0 || !c.anim_stiffness.idx.size())) return;
    const Table k = pbd_table(cfg.anim_drive_stiffness, c.anim_stiffness, dt, iterations);
    const Table damp = pbd_table(cfg.anim_drive_damping, c.anim_damping, dt, iterations);
    for (int32_t i = 0; i < p.size; ++i) {
        if (p.inv_m[i] == 0) continue;
        Vec3& pos = p.p_inv_m[i].p;
        pos -= (pos - p.interpolated_animation_positions[i]) * k.at(c.anim_stiffness, i);
        const Vec3 relative = (pos - p.x[i]) - p.animation_velocities[i] * dt;
        pos -= relative * damp.at(c.anim_damping, i);
    }
}

}  // namespace

void ClothConstraints::init(Host host)
{
    SpringSet* sets[] = {&edge, &bending};
    for (SpringSet* s : sets) {
        s->pairs.init(host); s->offsets.init(host); s->dists.init(host); s->lambdas.init(host); s->weights.idx.init(host);
        s->off.init(host);
    }
    elements.off.init(host);
    area.off.init(host);
    torn_triangles = nullptr;
    elements.quads.init(host); elements.offsets.init(host); elements.rest.init(host); elements.rest_sin.init(host); elements.rest_cos.init(host); elements.buckle_cos.init(host); elements.buckled.init(host);
    elements.stiffness.idx.init(host); elements.buckling_stiffness.idx.init(host); elements.lambdas.init(host);
    area.tris.init(host); area.offsets.init(host); area.barys.init(host); area.dists.init(host); area.weights.idx.init(host);
    area.lambdas.init(host);
    WeightIndices* all[] = {&tether_stiffness, &tether_scale, &anim_stiffness, &anim_damping, &drag, &lift, &outer_drag,
                            &outer_lift, &pressure};
    for (WeightIndices* w : all) w->idx.init(host);
}

bool constraints_build(Host host, const LodView& lod, const ages_cloth_config& config, ClothConstraints& out)
{
    out.init(host);
    out.xpbd = config.use_xpbd_constraints;
    Array<int32_t> edges(host, AGES_MEM_TEMP);
    if (!unique_edges(host, lod, edges)) return false;
    if (!build_springs(host, lod, edges, lod.map(AGES_CLOTH_MAP_EDGE_STIFFNESS), out.edge)) return false;
    // Bending springs join the two opposite vertices of each pair of adjacent triangles.
    Array<int32_t> cross(host, AGES_MEM_TEMP);
    for (int32_t i = 0; i + 1 < lod.mesh.crossing_edges.count; i += 2) {
        const int32_t a = lod.mesh.crossing_edges[i], b = lod.mesh.crossing_edges[i + 1];
        if (a == b || (lod.inv_mass[a] == 0 && lod.inv_mass[b] == 0)) continue;
        if (!cross.push(a) || !cross.push(b)) return false;
    }
    if (!build_springs(host, lod, cross, lod.map(AGES_CLOTH_MAP_BENDING_STIFFNESS), out.bending)) return false;
    if (!build_bending_elements(host, lod, config, out.elements)) return false;
    if (!build_area(host, lod, lod.map(AGES_CLOTH_MAP_AREA_STIFFNESS), out.area)) return false;

    // Per tether (indexed by the tether), from its dynamic particle's multiplier.
    const View<const Real> ts = lod.map(AGES_CLOTH_MAP_TETHER_STIFFNESS), tc = lod.map(AGES_CLOTH_MAP_TETHER_SCALE);
    Array<int32_t> dynamic(host, AGES_MEM_TEMP);
    for (int32_t i = 0; i < lod.tethers.count; ++i)
        if (!dynamic.push(lod.tethers[i].dynamic)) return false;
    if (!make_weights(ts, dynamic.data(), lod.tethers.count, 1, out.tether_stiffness)
        || !make_weights(tc, dynamic.data(), lod.tethers.count, 1, out.tether_scale))
        return false;

    const int32_t n = lod.particle_count;
    if (!make_weights(lod.map(AGES_CLOTH_MAP_ANIM_DRIVE_STIFFNESS), nullptr, n, 1, out.anim_stiffness)
        || !make_weights(lod.map(AGES_CLOTH_MAP_ANIM_DRIVE_DAMPING), nullptr, n, 1, out.anim_damping))
        return false;
    const int32_t* tris = lod.mesh.elements.count ? lod.mesh.elements.data[0].v : nullptr;
    const int32_t m = lod.mesh.elements.count;
    return make_weights(lod.map(AGES_CLOTH_MAP_DRAG), tris, m, 3, out.drag)
        && make_weights(lod.map(AGES_CLOTH_MAP_LIFT), tris, m, 3, out.lift)
        && make_weights(lod.map(AGES_CLOTH_MAP_OUTER_DRAG), tris, m, 3, out.outer_drag)
        && make_weights(lod.map(AGES_CLOTH_MAP_OUTER_LIFT), tris, m, 3, out.outer_lift)
        && make_weights(lod.map(AGES_CLOTH_MAP_PRESSURE), tris, m, 3, out.pressure);
}

void external_forces_apply(const ClothConstraints& c, const LodView& lod, const ages_cloth_config& cfg, ParticlesRange& p,
                           const Vec3& gravity, const Vec3& wind_velocity, Real wind_density, Real dt,
                           Real component_scale)
{
    for (int32_t i = 0; i < p.size; ++i) {
        p.v_prev[i] = p.v[i];
        if (p.inv_m[i] != 0) p.v[i] += gravity * dt;
    }
    // FVelocityAndPressureField. Forces use the start-of-substep velocities (v_prev).
    const Table cd = linear_table(cfg.drag, c.drag, 0, 10);
    const Table cdo = cfg.enable_outer_drag ? linear_table(cfg.outer_drag, c.outer_drag, 0, 10) : cd;
    const Table cl = linear_table(cfg.lift, c.lift, 0, 10);
    const Table clo = cfg.enable_outer_lift ? linear_table(cfg.outer_lift, c.outer_lift, 0, 10) : cl;
    const Table cp = linear_table(cfg.pressure, c.pressure, -1.e9f, 1.e9f);
    const WeightIndices& odi = cfg.enable_outer_drag ? c.outer_drag : c.drag;
    const WeightIndices& oli = cfg.enable_outer_lift ? c.outer_lift : c.lift;
    const Real quarter_rho = wind_density * kQuarter;
    // Pressure acts on area, which like mass is in component units: divided by the scale,
    // the world acceleration does not depend on it.
    const Real pressure_scale = kPressureScale / component_scale;
    constexpr Real kTurbulence = 1;   // FVelocityAndPressureField::DefaultTurbulenceRatio
    for (int32_t e = 0; e < lod.mesh.elements.count; ++e) {
        if (c.torn_triangles && c.torn_triangles[e]) continue;   // AGES: a torn triangle is gone
        const Tri& t = lod.mesh.elements[e];
        Vec3 n = Vec3::cross(p.x[t.v[1]] - p.x[t.v[0]], p.x[t.v[2]] - p.x[t.v[0]]);
        const Real area2 = n.safe_normalize();
        const Vec3 v = wind_velocity - (p.v_prev[t.v[0]] + p.v_prev[t.v[1]] + p.v_prev[t.v[2]]) * Real(1. / 3.);
        const Real vn = Vec3::dot(v, n);
        const Real v2 = v.size_squared();
        const Real turbulence = v2 > kSmallNumber ? (1 - kTurbulence) / v.size() + kTurbulence : Real(1);
        const Vec3 aero = vn >= 0
            ? v * ((cd.at(c.drag, e) - cl.at(c.lift, e)) * vn) + n * (cl.at(c.lift, e) * v2)
            : v * ((clo.at(oli, e) - cdo.at(odi, e)) * vn) - n * (clo.at(oli, e) * v2);
        const Vec3 force = aero * (quarter_rho * area2 * turbulence) + n * (area2 * Real(0.5) * cp.at(c.pressure, e) * pressure_scale);
        for (int j = 0; j < 3; ++j) p.v[t.v[j]] += force * (p.inv_m[t.v[j]] * dt);
    }
}

// 5.9 takes the centre-of-mass state before the external forces (v_prev here) and
// damps the velocities that include them.
void local_damping_apply(ParticlesRange& p, Real coefficient)
{
    if (coefficient <= 0) return;
    Vec3 xcm(0), vcm(0);
    Real mcm = 0;
    for (int32_t i = 0; i < p.size; ++i) {
        if (p.inv_m[i] == 0) continue;
        xcm += p.x[i] * p.m[i];
        vcm += p.v_prev[i] * p.m[i];
        mcm += p.m[i];
    }
    if (mcm == 0) return;
    xcm = xcm / mcm;
    vcm = vcm / mcm;
    Vec3 l(0);
    Matrix33 inertia = {};
    for (int32_t i = 0; i < p.size; ++i) {
        if (p.inv_m[i] == 0) continue;
        const Vec3 r = p.x[i] - xcm;
        l += Vec3::cross(r, p.v_prev[i] * p.m[i]);
        const Real r2 = r.size_squared();
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b) inertia.m[a][b] += ((a == b ? r2 : Real(0)) - r[a] * r[b]) * p.m[i];
    }
    const Real det = inertia.determinant();
    const Vec3 omega = det < kSmallNumber || !__builtin_isfinite(det) ? Vec3(0) : inertia.inverse() * l;
    for (int32_t i = 0; i < p.size; ++i) {
        if (p.inv_m[i] == 0) continue;
        p.v[i] += (vcm - p.v[i]) * coefficient + Vec3::cross(p.x[i] - xcm, omega) * coefficient;
    }
}

void global_damping_step(ParticlesRange& p, Real damping, Real solver_frequency, Real dt)
{
    const Real d = clampr(damping, 0, 1);
    Real position_factor = dt, velocity_factor = 1;
    if (d > 1 - Real(1.e-4)) {
        position_factor = velocity_factor = 0;
    } else if (d > Real(1.e-4)) {
        const Real l = logf_d(1 - d) * solver_frequency;
        velocity_factor = expf_d(l * dt);
        position_factor = (velocity_factor - 1) / l;
    }
    for (int32_t i = 0; i < p.size; ++i) {
        if (p.inv_m[i] == 0) continue;
        p.p_inv_m[i].p = p.x[i] + p.v[i] * position_factor;
        p.v[i] *= velocity_factor;
    }
}

void tethers_apply(const ClothConstraints& c, const LodView& lod, const ages_cloth_config& cfg, ParticlesRange& p,
                   const Parallel& par, Real dt, int32_t iterations)
{
    if (!lod.tethers.count) return;
    const Table k = pbd_table(cfg.tether_stiffness, c.tether_stiffness, dt, iterations);
    const Table scale = linear_table(cfg.tether_scale, c.tether_scale, 0.01f, 10);
    // Batches run one after another: a batch never holds two tethers of one particle.
    const int32_t batches = lod.tether_batch_offsets.count > 1 ? lod.tether_batch_offsets.count - 1 : 0;
    auto solve = [&](int32_t t) {
        const Tether& tether = lod.tethers[t];
        Vec3 dir = p.p_inv_m[tether.kinematic].p - p.p_inv_m[tether.dynamic].p;
        const Real length = dir.safe_normalize();
        const Real offset = length - tether.reference_length * scale.at(c.tether_scale, t);
        if (offset > 0) p.p_inv_m[tether.dynamic].p += dir * (offset * k.at(c.tether_stiffness, t));
    };
    if (!batches) {
        for (int32_t t = 0; t < lod.tethers.count; ++t) solve(t);
        return;
    }
    for (int32_t b = 0; b < batches; ++b) {
        struct Ctx { decltype(solve)* f; int32_t first; } ctx = {&solve, lod.tether_batch_offsets[b]};
        parallel_chunks(par, uint32_t(lod.tether_batch_offsets[b + 1] - lod.tether_batch_offsets[b]),
                        uint32_t(kParallelConstraintCount),
                        [](void* user, uint32_t, uint32_t begin, uint32_t end, uint32_t) {
                            const Ctx& x = *static_cast<const Ctx*>(user);
                            for (uint32_t i = begin; i < end; ++i) (*x.f)(x.first + int32_t(i));
                        }, &ctx);
    }
}

void constraints_begin_substep(ClothConstraints& c, const ages_cloth_config& cfg, const ParticlesRange& p)
{
    // Buckled when the fold exceeds the buckling ratio of the rest fold.
    const Real ratio = clampr(cfg.buckling_ratio, 0, 1);
    BendingSet& e = c.elements;
    const int32_t fold_count = cfg.use_bending_elements ? e.count() : 0;   // only the element form reads `buckled`
    if (fold_count && e.buckle_ratio != ratio) {   // |angle| > T  <=>  cos(angle) < cos(T), T = pi - ratio * (pi - |rest|)
        for (int32_t i = 0; i < e.count(); ++i)
            e.buckle_cos[uint32_t(i)] = dmath::cos(kPi - ratio * (kPi - absr(e.rest[uint32_t(i)])));
        e.buckle_ratio = ratio;
    }
    for (int32_t i = 0; i < fold_count; ++i) {
        const int32_t* q = e.quads.data() + i * 4;
        const Vec3 n1 = Vec3::cross(p.x[q[0]] - p.x[q[2]], p.x[q[1]] - p.x[q[2]]).get_safe_normal();
        const Vec3 n2 = Vec3::cross(p.x[q[1]] - p.x[q[3]], p.x[q[0]] - p.x[q[3]]).get_safe_normal();
        // A degenerate triangle has no fold (angle 0), which never buckles.
        const bool flat = n1.size_squared() == 0 || n2.size_squared() == 0;
        e.buckled[uint32_t(i)] = !flat && clampr(Vec3::dot(n1, n2), -1, 1) < e.buckle_cos[uint32_t(i)] ? 1 : 0;
    }
    for (uint32_t i = 0; i < c.edge.lambdas.size(); ++i) c.edge.lambdas[i] = 0;
    for (uint32_t i = 0; i < c.bending.lambdas.size(); ++i) c.bending.lambdas[i] = 0;
    for (uint32_t i = 0; i < c.elements.lambdas.size(); ++i) c.elements.lambdas[i] = 0;
    for (uint32_t i = 0; i < c.area.lambdas.size(); ++i) c.area.lambdas[i] = 0;
}

void constraints_iterate(ClothConstraints& c, const LodView& lod, const ages_cloth_config& cfg, ParticlesRange& p,
                         const Parallel& par, Real dt, int32_t iterations)
{
    springs_apply(c.edge, cfg.edge_stiffness, c.xpbd != 0, p, par, dt, iterations);
    if (cfg.use_bending_elements) elements_apply(c.elements, cfg, c.xpbd != 0, p, par, dt, iterations);
    else springs_apply(c.bending, cfg.bending_stiffness, c.xpbd != 0, p, par, dt, iterations);
    area_apply(c.area, cfg.area_stiffness, c.xpbd != 0, p, par, dt, iterations);
    max_distance_apply(lod.map(AGES_CLOTH_MAP_MAX_DISTANCE), p);
    backstop_apply(lod.map(AGES_CLOTH_MAP_BACKSTOP_RADIUS), lod.map(AGES_CLOTH_MAP_BACKSTOP_DISTANCE),
                   cfg.use_legacy_backstop != 0, p);
    anim_drive_apply(c, cfg, p, dt, iterations);
}

}  // namespace cloth
}  // namespace ages
