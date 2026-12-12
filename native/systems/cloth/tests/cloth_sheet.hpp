// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A hand-built square sheet (no cook needed) and a driver around instance_step.
// Internal units: cm, up = +Z.
#ifndef AGES_CLOTH_TEST_SHEET_HPP
#define AGES_CLOTH_TEST_SHEET_HPP

#include <math.h>
#include <vector>

#include "tests/test_support.hpp"

#include "epic/core/config_defaults.hpp"
#include "epic/solver/instance.hpp"

namespace clt {

using namespace ages::cloth;

struct Sheet {
    int n;
    std::vector<Vec3> positions, normals;
    std::vector<Real> inv_mass, maps;
    std::vector<uint32_t> targets;
    std::vector<Tri> tris;
    std::vector<int32_t> crossing, bending, offsets, adjacency, batches;
    std::vector<Tether> tethers;
    LodView lod = {};

    // n x n vertices in the XY plane at height z, `spacing` cm apart.
    Sheet(int count, Real spacing, Real z = 0) : n(count)
    {
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                positions.push_back(Vec3(Real(x) * spacing, Real(y) * spacing, z));
                normals.push_back(Vec3(0, 0, 1));
                inv_mass.push_back(Real(1) / Real(0.001));
            }
        for (int y = 0; y + 1 < n; ++y)
            for (int x = 0; x + 1 < n; ++x) {
                const int a = y * n + x, b = a + 1, c = a + n, d = c + 1;
                tris.push_back(Tri{{a, b, d}});
                tris.push_back(Tri{{a, d, c}});
                crossing.push_back(b);   // across the cell diagonal
                crossing.push_back(c);
                bending.insert(bending.end(), {a, d, b, c});   // shared edge, then opposite points
                if (x + 2 < n) {   // across x edges
                    crossing.push_back(a); crossing.push_back(d + 1);
                    bending.insert(bending.end(), {b, d, a, d + 1});
                }
                if (y + 2 < n) {   // across y edges
                    crossing.push_back(a); crossing.push_back(d + n);
                    bending.insert(bending.end(), {c, d, a, d + n});
                }
            }
    }
    void pin(int i) { inv_mass[size_t(i)] = 0; }
    // One tether per dynamic particle to each given anchor, one batch per anchor.
    void add_tethers(const std::vector<int>& anchors)
    {
        batches.push_back(0);
        for (int anchor : anchors) {
            for (int i = 0; i < n * n; ++i)
                if (inv_mass[size_t(i)] != 0)
                    tethers.push_back(Tether{anchor, i, (positions[size_t(i)] - positions[size_t(anchor)]).size()});
            batches.push_back(int32_t(tethers.size()));
        }
    }
    void add_map(uint32_t target, Real value)
    {
        targets.push_back(target);
        maps.insert(maps.end(), size_t(n * n), value);
    }
    // Call after the last pin/tether/map.
    const LodView& finish()
    {
        const int particles = n * n;
        offsets.assign(size_t(particles) + 1, 0);
        for (const Tri& t : tris)
            for (int k = 0; k < 3; ++k) ++offsets[size_t(t.v[k]) + 1];
        for (int i = 0; i < particles; ++i) offsets[size_t(i) + 1] += offsets[size_t(i)];
        adjacency.assign(tris.size() * 3, 0);
        std::vector<int32_t> at(offsets.begin(), offsets.end() - 1);
        for (size_t t = 0; t < tris.size(); ++t)
            for (int k = 0; k < 3; ++k) adjacency[size_t(at[size_t(tris[t].v[k])]++)] = int32_t(t);

        lod.positions = {positions.data(), particles};
        lod.normals = {normals.data(), particles};
        lod.inv_mass = {inv_mass.data(), particles};
        lod.mesh.elements = {tris.data(), int32_t(tris.size())};
        lod.mesh.crossing_edges = {crossing.data(), int32_t(crossing.size())};
        lod.mesh.bending_elements = {bending.data(), int32_t(bending.size())};
        lod.mesh.point_to_triangle_offsets = {offsets.data(), int32_t(offsets.size())};
        lod.mesh.point_to_triangle = {adjacency.data(), int32_t(adjacency.size())};
        lod.tethers = {tethers.data(), int32_t(tethers.size())};
        lod.tether_batch_offsets = {batches.data(), int32_t(batches.size())};
        lod.maps = {maps.data(), int32_t(maps.size())};
        lod.map_targets = {targets.data(), int32_t(targets.size())};
        lod.particle_count = particles;
        return lod;
    }
};

inline ages_cloth_config default_config()
{
    ages_cloth_config c = {};
    c.size = sizeof c;
    c.version = AGES_CLOTH_CONFIG_VERSION;
    config_defaults_ue(c);
    return c;
}

inline StepInput still_input()
{
    StepInput in = {};
    in.delta_time = Real(1.0 / 60.0);
    in.velocity_scale = 1;
    in.component_to_world = RigidTransform3::identity();
    in.world_gravity = Vec3(0, 0, Real(-980.665));
    in.wind_density = Real(1.225e-6);
    return in;
}

inline void steps(Instance& inst, const StepInput& in, int count, const Parallel& par = Parallel{nullptr, 0, 0})
{
    StepOutput out;
    for (int i = 0; i < count; ++i) instance_step(inst, in, par, out);
}

// Mean and worst |length / rest - 1| over the edge springs.
inline void edge_strain(const Instance& inst, double& mean, double& worst)
{
    const SpringSet& s = inst.constraints.edge;
    mean = worst = 0;
    for (int32_t i = 0; i < s.count(); ++i) {
        const Vec3 d = inst.x[uint32_t(s.pairs[uint32_t(i) * 2])] - inst.x[uint32_t(s.pairs[uint32_t(i) * 2 + 1])];
        const double e = fabs(double(d.size() / s.dists[uint32_t(i)]) - 1.0);
        mean += e;
        if (e > worst) worst = e;
    }
    if (s.count()) mean /= s.count();
}

inline bool finite_state(const Instance& inst)
{
    for (int32_t i = 0; i < inst.particle_count(); ++i) {
        const Vec3 p = inst.x[uint32_t(i)];
        if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z)) return false;
    }
    return true;
}

}  // namespace clt

#endif
