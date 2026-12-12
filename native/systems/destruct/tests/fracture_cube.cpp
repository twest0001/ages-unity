// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Voronoi, brick and radial fracture of a unit cube: volumes add up, builds repeat, and
// the blob loads. Also: an open mesh is refused.
#include <math.h>

#include "destruct_test.hpp"

using namespace test;

static const ages_vec3 kCube[8] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
static const uint32_t kTriangles[36] = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
                                        2, 3, 7, 2, 7, 6, 1, 2, 6, 1, 6, 5, 0, 4, 7, 0, 7, 3};

static ages_destruct_mesh_desc cube(uint32_t index_count)
{
    ages_destruct_mesh_desc m = {};
    m.size = sizeof(m);
    m.version = AGES_DESTRUCT_MESH_DESC_VERSION;
    m.positions = {kCube, 8, sizeof(ages_vec3), 0};
    m.indices = {kTriangles, index_count, sizeof(uint32_t), 0};
    return m;
}

static std::vector<uint8_t> build(Fixture& f, int32_t method)
{
    const ages_destruct_mesh_desc mesh = cube(36);
    ages_destruct_builder builder = {};
    CHECK(f.api->builder_create(f.ctx, &mesh, &builder) == AGES_OK);
    ages_destruct_fracture_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_DESTRUCT_FRACTURE_DESC_VERSION;
    d.method = method;
    d.seed = 7;
    d.site_count = 20;
    d.interior_material = 1;
    d.brick_size = {0.5f, 0.25f, 1.0f};
    d.brick_rotation.w = 1.0f;
    d.center = {0.5f, 0.5f, 0.5f};
    d.axis = {0.0f, 0.0f, 1.0f};
    d.radius = 0.5f;
    d.radial_steps = 3;
    d.angular_steps = 8;
    d.jitter = 0.5f;
    ages_destruct_fracture_report report = {};
    CHECK(f.api->builder_fracture(f.ctx, builder, &d, &report) == AGES_OK);
    CHECK(report.pieces_created >= 2);

    uint32_t count = 0;
    CHECK(f.api->builder_nodes(f.ctx, builder, nullptr, 0, &count) == AGES_ERR_BUFFER_TOO_SMALL);
    std::vector<ages_destruct_node> nodes(count);
    CHECK(f.api->builder_nodes(f.ctx, builder, nodes.data(), count, &count) == AGES_OK);
    double volume = 0.0;
    for (const auto& n : nodes)
        if (!n.child_count) volume += n.volume;
    CHECK(fabs(volume - 1.0) < 1e-3);

    ages_destruct_cook_desc cook = {};
    CHECK(f.api->default_cook(f.ctx, &cook) == AGES_OK);
    std::vector<uint8_t> blob;
    ages_writer w = {&blob, write_vector};
    CHECK(f.api->builder_cook(f.ctx, builder, &cook, &w) == AGES_OK);
    CHECK(f.api->builder_destroy(f.ctx, builder) == AGES_OK);
    return blob;
}

int main()
{
    {
        Fixture f;
        uint64_t id = 1;
        for (const int32_t method : {AGES_DESTRUCT_FRACTURE_VORONOI, AGES_DESTRUCT_FRACTURE_BRICK, AGES_DESTRUCT_FRACTURE_RADIAL}) {
            const std::vector<uint8_t> first = build(f, method), second = build(f, method);
            CHECK(!first.empty() && first == second);
            CHECK(f.api->asset_register(f.ctx, id, first.data(), first.size()) == AGES_OK);
            ages_destruct_asset_info info = {};
            CHECK(f.api->asset_info(f.ctx, id, &info) == AGES_OK);
            CHECK(info.leaf_count >= 2 && info.edge_count >= info.leaf_count - 1);
            ++id;
        }
        const ages_destruct_mesh_desc open = cube(33);
        ages_destruct_builder builder = {};
        CHECK(f.api->builder_create(f.ctx, &open, &builder) == AGES_DESTRUCT_ERR_NOT_CLOSED);
    }
    return finish("fracture_cube");
}
