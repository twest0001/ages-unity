// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Roots on a flat quad bind to it, and moving the quad's vertices moves the hair
// rigidly with them.
#include "hair_test.hpp"

int main()
{
    {
        test::Fixture fx(false);
        // The patch grows from the plane x = 0, y in [0, 6], z in [100, 106].
        const ages_vec3 positions[4] = {{0, -2, 98}, {0, 8, 98}, {0, 8, 108}, {0, -2, 108}};
        const uint32_t indices[6] = {0u, 1u, 2u, 0u, 2u, 3u};
        ages_hair_mesh_desc mesh = {};
        mesh.size = sizeof(mesh);
        mesh.version = AGES_HAIR_COOK_VERSION;
        mesh.vertex_count = 4u;
        mesh.index_count = 6u;
        mesh.positions = positions;
        mesh.indices = indices;
        ages_hair_binding_settings settings = {};
        settings.size = sizeof(settings);
        settings.version = AGES_HAIR_COOK_VERSION;
        settings.max_distance_m = 0.01f;
        test::Bytes blob;
        const ages_writer w = {&blob, test::write_bytes};
        CHECK(fx.api->binding_cook(fx.ctx, 1u, &mesh, &settings, &w) == AGES_OK);
        CHECK(fx.api->asset_register(fx.ctx, 2u, blob.data(), blob.size()) == AGES_OK);

        ages_hair_instance_desc d = {};
        d.size = sizeof(d);
        d.version = AGES_HAIR_STRUCT_VERSION;
        d.groom = 1u;
        d.binding = 2u;
        CHECK(fx.api->instance_create(fx.ctx, &d, &fx.inst) == AGES_OK);
        fx.resize();
        ages_hair_binding_info info = {};
        info.size = sizeof(info);
        info.version = AGES_HAIR_STRUCT_VERSION;
        CHECK(fx.api->binding_info(fx.ctx, 2u, &info) == AGES_OK);
        CHECK(info.unique_vertex_count == 4u && info.unique_triangle_count == 2u);

        // Skinned = rest, shifted by 5 cm in y: with simulation off the deltas stay
        // zero and the guides sit at the shifted rest shape.
        ages_vec3 skinned[4];
        for (int i = 0; i < 4; ++i) skinned[i] = {positions[i].x, positions[i].y + 5.0f, positions[i].z};
        ages_hair_frame_input in = fx.input(1.0f / 60.0f);
        in.flags = 0u;
        in.skinned_vertices = {skinned, 4u, sizeof(ages_vec3), 0};
        ages_hair_frame_info frame = {};
        frame.size = sizeof(frame);
        frame.version = AGES_HAIR_STRUCT_VERSION;
        CHECK(fx.api->frame_begin(fx.ctx, &in, 1u, &frame) == AGES_OK);
        CHECK(fx.api->simulate_range(fx.ctx, 0u, frame.item_count) == AGES_OK);
        CHECK(fx.api->frame_end(fx.ctx, nullptr) == AGES_OK);
        for (const ages_hair_debug_point& p : fx.points()) CHECK(p.position.y > 4.9f && p.position.y < 11.1f);
        for (const ages_hair_gpu_guide_delta& g : fx.deltas)
            CHECK(fabsf(g.delta[0]) < 1e-3f && fabsf(g.delta[1]) < 1e-3f && fabsf(g.delta[2]) < 1e-3f);
    }
    return test::done("binding_projection");
}
