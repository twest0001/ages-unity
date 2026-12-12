// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Euclidean tethers pick the nearest kinematic particle of each island; geodesic
// tethers match brute-force shortest paths; at most four per particle.
#include "cloth_c_common.hpp"

using ages::cloth::AssetView;
using ages::cloth::LodView;
using ages::cloth::Tether;

namespace {

// Shortest path (cm) from `seed` through dynamic vertices, by repeated relaxation.
std::vector<float> paths(const rig::Mesh& m, uint32_t seed)
{
    std::vector<float> d(m.vertices(), 1e30f);
    d[seed] = 0;
    for (bool changed = true; changed;) {
        changed = false;
        for (size_t t = 0; t < m.indices.size(); t += 3) {
            for (int c = 0; c < 3; ++c) {
                for (int o = 1; o < 3; ++o) {
                    const uint32_t a = m.indices[t + c], b = m.indices[t + (c + o) % 3];
                    if (m.max_distance[b] == 0.0f) continue;
                    const float next = d[a] + 100.0f * rig::distance(m.positions[a], m.positions[b]);
                    if (next < d[b] - 1e-6f) d[b] = next, changed = true;
                }
            }
        }
    }
    return d;
}

void check(bool geodesic, uint32_t islands)
{
    rig::Cloth cloth;
    rig::Mesh mesh = rig::grid(9, 9, 0.1f);
    if (islands == 2)
        for (uint32_t x = 0; x < 9; ++x) mesh.max_distance[8 * 9 + x] = 0.0f;   // bottom row too
    ages_cloth_config config = cloth.defaults();
    config.use_geodesic_distance = geodesic ? 1u : 0u;
    test::Bytes blob;
    CHECK(rig::cook(cloth, {mesh}, &config, blob) == AGES_OK);
    AssetView view;
    CHECK(ages::cloth::validate_asset(blob.data(), blob.size(), &view) == AGES_OK);
    if (test::g_failures) return;
    const LodView& lod = view.lods[0];

    std::vector<std::vector<Tether>> found(mesh.vertices());
    for (int32_t i = 0; i < lod.tethers.count; ++i) found[size_t(lod.tethers[i].dynamic)].push_back(lod.tethers[i]);

    for (uint32_t v = 0; v < mesh.vertices(); ++v) {
        if (mesh.max_distance[v] == 0.0f) {
            CHECK(found[v].empty());
            continue;
        }
        CHECK(found[v].size() == islands && found[v].size() <= 4);
        for (const Tether& t : found[v]) {
            const uint32_t k = uint32_t(t.kinematic);
            CHECK(mesh.max_distance[k] == 0.0f);
            // The nearest end of the island the tether belongs to (rows 0 and 8).
            const uint32_t row = k / 9;
            float best = 1e30f;
            for (uint32_t x = 0; x < 9; ++x) {
                const uint32_t seed = row * 9 + x;
                const float d = geodesic ? paths(mesh, seed)[v]
                                         : 100.0f * rig::distance(mesh.positions[seed], mesh.positions[v]);
                best = d < best ? d : best;
            }
            CHECK(fabsf(t.reference_length - best) < 1e-2f);
        }
    }
}

}  // namespace

int main()
{
    test::section("ages_cloth_cook_tethers", [] {
        for (uint32_t islands = 1; islands <= 2; ++islands) {
            check(false, islands);
            check(true, islands);
        }
    });
    return test::g_failures ? 1 : 0;
}
