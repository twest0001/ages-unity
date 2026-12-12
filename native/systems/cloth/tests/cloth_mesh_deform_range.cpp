// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Strided outputs land in the right bytes, split ranges equal one full range, and
// before the first step (identity transforms) component and world space agree.
// A stepped instance needs Track A's step; this covers the write-back path only.
#include "cloth_c_common.hpp"

int main()
{
    test::section("ages_cloth_mesh_deform_range", [] {
        rig::Cloth cloth;
        const rig::Mesh mesh = rig::grid(13, 13, 0.1f);   // 169 vertices: three chunks
        test::Bytes asset, binding;
        CHECK(rig::cook(cloth, {mesh}, nullptr, asset) == AGES_OK);
        const std::vector<ages_vec3> normals = rig::normals_of(mesh.positions, mesh.indices);
        const std::vector<ages_cloth_vec4> tangents(mesh.vertices(), ages_cloth_vec4{1, 0, 0, 1});
        CHECK(rig::cook_binding(cloth, asset, mesh, normals, tangents, 0, 0, false, binding) == AGES_OK);
        CHECK(cloth.api->asset_register(cloth.ctx, 1, asset.data(), asset.size(), 0) == AGES_OK);
        CHECK(cloth.api->asset_register(cloth.ctx, 2, binding.data(), binding.size(), 0) == AGES_OK);

        const uint32_t bone_map[1] = {0};
        ages_cloth_instance_desc desc = {};
        desc.size = sizeof desc;
        desc.version = AGES_CLOTH_DESC_VERSION;
        desc.asset_id = 1;
        desc.bone_map = bone_map;
        desc.bone_count = 1;
        ages_cloth_instance instance = {0};
        CHECK(cloth.api->instance_create(cloth.ctx, &desc, &instance) == AGES_OK);
        if (test::g_failures) return;

        const uint32_t n = mesh.vertices();
        for (uint32_t stride : {32u, 48u}) {
            auto run = [&](int32_t space, bool split, std::vector<uint8_t>& out) {
                out.assign(size_t(stride) * n * 2, 0xCD);
                ages_cloth_deform_item items[2] = {};
                for (uint32_t i = 0; i < 2; ++i) {
                    items[i].instance = instance;
                    items[i].binding_id = 2;
                    items[i].vertex_offset = i * n;
                    items[i].space = space;
                }
                ages_cloth_deform_frame frame = {};
                frame.size = sizeof frame;
                frame.version = AGES_CLOTH_DESC_VERSION;
                frame.items = items;
                frame.item_count = 2;
                frame.positions = ages_view{out.data(), uint64_t(n) * 2, stride, 0};
                frame.normals = ages_view{out.data() + 12, uint64_t(n) * 2, stride, 0};
                if (stride == 48) frame.tangents = ages_view{out.data() + 24, uint64_t(n) * 2, stride, 0};
                if (split) {
                    CHECK(cloth.api->deform_range(cloth.ctx, &frame, 1, 2, 0) == AGES_OK);
                    CHECK(cloth.api->deform_range(cloth.ctx, &frame, 0, 1, 0) == AGES_OK);
                } else {
                    CHECK(cloth.api->deform_range(cloth.ctx, &frame, 0, 2, 0) == AGES_OK);
                }
            };
            std::vector<uint8_t> full, split, world;
            run(AGES_CLOTH_SPACE_COMPONENT, false, full);
            run(AGES_CLOTH_SPACE_COMPONENT, true, split);
            run(AGES_CLOTH_SPACE_WORLD, false, world);
            CHECK(full == split && full == world);

            const uint32_t used = stride == 48 ? 40u : 24u;   // tangents end at 24 + 16
            for (uint32_t v = 0; v < 2 * n; ++v) {
                ages_vec3 p, normal;
                memcpy(&p, &full[size_t(v) * stride], sizeof p);
                memcpy(&normal, &full[size_t(v) * stride + 12], sizeof normal);
                CHECK(rig::distance(p, mesh.positions[v % n]) < 1e-4f);
                CHECK(rig::distance(normal, normals[v % n]) < 1e-3f);
                for (uint32_t b = used; b < stride; ++b) CHECK(full[size_t(v) * stride + b] == 0xCD);
            }
        }
        CHECK(cloth.api->instance_destroy(cloth.ctx, instance) == AGES_OK);
    });
    return test::g_failures ? 1 : 0;
}
