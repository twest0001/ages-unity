// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A render mesh equal to the sim mesh follows the sim under random deformation;
// the five-influence weights sum to 1; fixed vertices are marked skinned; tangents
// keep their handedness.
#include "cloth_c_common.hpp"

using ages::cloth::AssetView;
using ages::cloth::BindingView;
using ages::cloth::MeshToMeshVertData;
using ages::cloth::Vec3;
using ages::cloth::Vec4;

int main()
{
    test::section("ages_cloth_mesh_binding", [] {
        rig::Cloth cloth;
        const rig::Mesh mesh = rig::grid(9, 9, 0.1f);
        test::Bytes asset;
        CHECK(rig::cook(cloth, {mesh}, nullptr, asset) == AGES_OK);
        AssetView av;
        CHECK(ages::cloth::validate_asset(asset.data(), asset.size(), &av) == AGES_OK);
        if (test::g_failures) return;
        const std::vector<ages_vec3> normals = rig::normals_of(mesh.positions, mesh.indices);
        const std::vector<ages_cloth_vec4> tangents(mesh.vertices(), ages_cloth_vec4{1, 0, 0, -1});

        // A deformed sim mesh in the library's centimetres.
        test::Random rng(7);
        std::vector<ages_vec3> deformed = mesh.positions;
        for (ages_vec3& p : deformed) {
            p.x = (p.x + rng.range(-0.02f, 0.02f)) * 100.0f;
            p.y = (p.y + rng.range(-0.05f, 0.05f)) * 100.0f;
            p.z = (p.z + rng.range(-0.02f, 0.02f)) * 100.0f;
        }
        const std::vector<ages_vec3> deformed_normals = rig::normals_of(deformed, mesh.indices);
        std::vector<Vec3> sim_p, sim_n;
        for (uint32_t i = 0; i < mesh.vertices(); ++i) {
            sim_p.push_back(Vec3(deformed[i].x, deformed[i].y, deformed[i].z));
            sim_n.push_back(Vec3(deformed_normals[i].x, deformed_normals[i].y, deformed_normals[i].z));
        }

        for (uint32_t flags : {0u, uint32_t(AGES_CLOTH_BIND_MULTIPLE_INFLUENCES)}) {
            test::Bytes binding;
            CHECK(rig::cook_binding(cloth, asset, mesh, normals, tangents, flags, 0.15f, false, binding) == AGES_OK);
            BindingView bv;
            CHECK(ages::cloth::validate_binding(binding.data(), binding.size(), av, &bv) == AGES_OK);
            if (test::g_failures) return;
            const BindingView::Lod& lod = bv.lods[0];
            CHECK(lod.render_vertex_count == int32_t(mesh.vertices()));
            CHECK(lod.influence_count == (flags ? 5 : 1));

            for (int32_t v = 0; v < lod.render_vertex_count; ++v) {
                float sum = 0;
                for (int32_t k = 0; k < lod.influence_count; ++k)
                    sum += lod.mapping[v * lod.influence_count + k].weight;
                CHECK(fabsf(sum - 1.0f) < 1e-5f);
            }

            ages::cloth::WrapDeformInput in = {};
            in.mapping = lod.mapping;
            in.influence_count = lod.influence_count;
            in.sim_positions = sim_p.data();
            in.sim_normals = sim_n.data();
            std::vector<Vec3> p(mesh.vertices()), n(mesh.vertices());
            std::vector<Vec4> t(mesh.vertices());
            ages::cloth::wrap_deform(in, 0, lod.render_vertex_count, p.data(), n.data(), t.data());
            for (uint32_t v = 0; v < mesh.vertices(); ++v) {
                CHECK(t[v].w == -1.0f);
                // One influence reproduces the sim; five are an average of neighbours.
                if (!flags) CHECK((p[v] - sim_p[v]).size() < 1e-2f);
            }
        }

        // Fixed vertices blend to the skinned position, free ones do not.
        test::Bytes binding;
        CHECK(rig::cook_binding(cloth, asset, mesh, normals, {}, AGES_CLOTH_BIND_SMOOTH_TRANSITIONS, 0, true, binding)
              == AGES_OK);
        BindingView bv;
        CHECK(ages::cloth::validate_binding(binding.data(), binding.size(), av, &bv) == AGES_OK);
        if (test::g_failures) return;
        for (uint32_t x = 0; x < 9; ++x) {
            const MeshToMeshVertData& bottom = bv.lods[0].mapping[int32_t(8 * 9 + x)];
            CHECK(bottom.source_mesh_vert_indices[3] == 0);
        }
        const MeshToMeshVertData& corner = bv.lods[0].mapping[0];
        CHECK(corner.source_mesh_vert_indices[3] > 0);
    });
    return test::g_failures ? 1 : 0;
}
