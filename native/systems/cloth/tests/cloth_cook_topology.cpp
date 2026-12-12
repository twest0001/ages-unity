// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cooked edges, bending elements, crossing edges and point-to-triangle maps match
// a brute-force construction. (Constraint colouring happens at instance creation
// and is tested with Track A's colouring.)
#include <algorithm>
#include <map>
#include <set>
#include <utility>

#include "cloth_c_common.hpp"

using ages::cloth::AssetView;
using ages::cloth::LodView;

int main()
{
    test::section("ages_cloth_cook_topology", [] {
        rig::Cloth cloth;
        const rig::Mesh mesh = rig::grid(11, 7, 0.1f);
        test::Bytes blob;
        CHECK(rig::cook(cloth, {mesh}, nullptr, blob) == AGES_OK);
        AssetView view;
        CHECK(ages::cloth::validate_asset(blob.data(), blob.size(), &view) == AGES_OK);
        if (test::g_failures) return;
        const LodView& lod = view.lods[0];
        CHECK(lod.particle_count == int32_t(mesh.vertices()));
        CHECK(lod.mesh.elements.count == int32_t(mesh.indices.size() / 3));
        CHECK(lod.kinematic_count == 11);

        // Edge -> the opposite vertices of its triangles.
        std::map<std::pair<int32_t, int32_t>, std::vector<int32_t>> edges;
        std::vector<std::vector<int32_t>> incident(mesh.vertices());
        for (size_t t = 0; t < mesh.indices.size() / 3; ++t) {
            for (int c = 0; c < 3; ++c) {
                const int32_t a = int32_t(mesh.indices[3 * t + c]), b = int32_t(mesh.indices[3 * t + (c + 1) % 3]);
                edges[{std::min(a, b), std::max(a, b)}].push_back(int32_t(mesh.indices[3 * t + (c + 2) % 3]));
                incident[size_t(a)].push_back(int32_t(t));
            }
        }
        CHECK(lod.mesh.edges.count == int32_t(edges.size()) * 2);
        int32_t at = 0;
        for (const auto& e : edges) {   // sorted, as the cook stores them
            if (at + 1 >= lod.mesh.edges.count) break;
            CHECK(lod.mesh.edges[at] == e.first.first && lod.mesh.edges[at + 1] == e.first.second);
            at += 2;
        }

        size_t interior = 0;
        for (const auto& e : edges)
            if (e.second.size() == 2) ++interior;
        CHECK(lod.mesh.bending_elements.count == int32_t(interior) * 4);
        CHECK(lod.mesh.crossing_edges.count == int32_t(interior) * 2);
        std::set<std::pair<int32_t, int32_t>> seen;
        for (int32_t q = 0; q * 4 < lod.mesh.bending_elements.count; ++q) {
            const int32_t* v = &lod.mesh.bending_elements.data[4 * q];
            const auto it = edges.find({v[0], v[1]});
            CHECK(it != edges.end() && it->second.size() == 2);
            if (it == edges.end() || it->second.size() != 2) continue;
            CHECK(seen.insert(it->first).second);
            CHECK((v[2] == it->second[0] && v[3] == it->second[1]) || (v[2] == it->second[1] && v[3] == it->second[0]));
            CHECK(lod.mesh.crossing_edges[2 * q] == v[2] && lod.mesh.crossing_edges[2 * q + 1] == v[3]);
        }

        for (uint32_t p = 0; p < mesh.vertices(); ++p) {
            const int32_t begin = lod.mesh.point_to_triangle_offsets[int32_t(p)];
            const int32_t end = lod.mesh.point_to_triangle_offsets[int32_t(p) + 1];
            CHECK(end - begin == int32_t(incident[p].size()));
            for (int32_t k = begin; k < end && k - begin < int32_t(incident[p].size()); ++k)
                CHECK(lod.mesh.point_to_triangle[k] == incident[p][size_t(k - begin)]);
        }
    });
    return test::g_failures ? 1 : 0;
}
