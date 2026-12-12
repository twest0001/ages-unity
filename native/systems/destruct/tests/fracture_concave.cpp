// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Fracture of shapes that are not convex: a box with a closed cavity, a U, and a
// mesh of two separate solids (a compound). Volumes add up, every piece is
// closed, a cut that leaves two islands gives two pieces, the cavity stays with
// its solid, builds repeat byte for byte, and a body holding a concave cluster
// collides with its children's hulls (a concave child with one shape per convex part).
#include <math.h>

#include <map>
#include <tuple>

#include "destruct_test.hpp"

using namespace test;

namespace {

// A closed surface around the filled cells of an nx * ny * nz grid of unit cells:
// two triangles for every face between a filled and an empty cell, wound outward.
struct Voxels {
    int nx, ny, nz;
    std::vector<uint8_t> cells;
    std::vector<ages_vec3> positions;
    std::vector<uint32_t> indices;
    std::vector<uint16_t> materials;

    Voxels(int x, int y, int z) : nx(x), ny(y), nz(z), cells(size_t(x * y * z), 0) {}
    bool at(int x, int y, int z) const
    {
        return x >= 0 && y >= 0 && z >= 0 && x < nx && y < ny && z < nz && cells[size_t((z * ny + y) * nx + x)];
    }
    void set(int x, int y, int z, bool v = true) { cells[size_t((z * ny + y) * nx + x)] = v; }
    void quad(ages_vec3 a, ages_vec3 b, ages_vec3 c, ages_vec3 d, uint16_t material)
    {
        const uint32_t base = uint32_t(positions.size());
        positions.insert(positions.end(), {a, b, c, d});
        indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        materials.insert(materials.end(), {material, material});
    }
    void build()
    {
        for (int z = 0; z < nz; ++z)
            for (int y = 0; y < ny; ++y)
                for (int x = 0; x < nx; ++x) {
                    if (!at(x, y, z)) continue;
                    const float X = float(x), Y = float(y), Z = float(z);
                    // Counter-clockwise seen from outside.
                    if (!at(x + 1, y, z)) quad({X + 1, Y, Z}, {X + 1, Y + 1, Z}, {X + 1, Y + 1, Z + 1}, {X + 1, Y, Z + 1}, 0);
                    if (!at(x - 1, y, z)) quad({X, Y, Z}, {X, Y, Z + 1}, {X, Y + 1, Z + 1}, {X, Y + 1, Z}, 0);
                    if (!at(x, y + 1, z)) quad({X, Y + 1, Z}, {X, Y + 1, Z + 1}, {X + 1, Y + 1, Z + 1}, {X + 1, Y + 1, Z}, 1);
                    if (!at(x, y - 1, z)) quad({X, Y, Z}, {X + 1, Y, Z}, {X + 1, Y, Z + 1}, {X, Y, Z + 1}, 1);
                    if (!at(x, y, z + 1)) quad({X, Y, Z + 1}, {X + 1, Y, Z + 1}, {X + 1, Y + 1, Z + 1}, {X, Y + 1, Z + 1}, 2);
                    if (!at(x, y, z - 1)) quad({X, Y, Z}, {X, Y + 1, Z}, {X + 1, Y + 1, Z}, {X + 1, Y, Z}, 2);
                }
    }
    ages_destruct_mesh_desc desc() const
    {
        ages_destruct_mesh_desc m = {};
        m.size = sizeof(m);
        m.version = AGES_DESTRUCT_MESH_DESC_VERSION;
        m.positions = {positions.data(), positions.size(), sizeof(ages_vec3), 0};
        m.indices = {indices.data(), indices.size(), sizeof(uint32_t), 0};
        m.materials = {materials.data(), materials.size(), sizeof(uint16_t), 0};
        return m;
    }
};

Voxels hollow_box()
{
    Voxels v(4, 4, 4);
    for (int z = 0; z < 4; ++z)
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x) v.set(x, y, z, !(x >= 1 && x <= 2 && y >= 1 && y <= 2 && z >= 1 && z <= 2));
    v.build();
    return v;
}

Voxels u_shape()
{
    Voxels v(3, 3, 1);
    for (int x = 0; x < 3; ++x) v.set(x, 0, 0);
    v.set(0, 1, 0);
    v.set(0, 2, 0);
    v.set(2, 1, 0);
    v.set(2, 2, 0);
    v.build();
    return v;
}

Voxels two_cubes()
{
    Voxels v(4, 1, 1);
    v.set(0, 0, 0);
    v.set(1, 0, 0);
    v.set(3, 0, 0);
    v.build();
    return v;
}

ages_destruct_fracture_desc fracture(int32_t method, uint32_t sites, uint64_t seed)
{
    ages_destruct_fracture_desc d = {};
    d.size = sizeof(d);
    d.version = AGES_DESTRUCT_FRACTURE_DESC_VERSION;
    d.method = method;
    d.seed = seed;
    d.site_count = sites;
    d.interior_material = 3;
    d.brick_rotation.w = 1.0f;
    return d;
}

std::vector<ages_destruct_node> nodes_of(Fixture& f, ages_destruct_builder b)
{
    uint32_t count = 0;
    f.api->builder_nodes(f.ctx, b, nullptr, 0, &count);
    std::vector<ages_destruct_node> nodes(count);
    CHECK(f.api->builder_nodes(f.ctx, b, nodes.data(), count, &count) == AGES_OK);
    return nodes;
}

double leaf_volume(const std::vector<ages_destruct_node>& nodes)
{
    double v = 0.0;
    for (const auto& n : nodes)
        if (!n.child_count) v += n.volume;
    return v;
}

// Every leaf's render triangles form a closed surface: each directed edge has
// its reverse within the same leaf. Returns the number of open edges.
uint32_t open_edges(Fixture& f, ages_destruct_builder b, uint32_t* materials_seen)
{
    ages_destruct_render_mesh q = {};
    q.size = sizeof(q);
    q.version = AGES_DESTRUCT_RENDER_MESH_VERSION;
    CHECK(f.api->builder_render_mesh(f.ctx, b, &q) == AGES_OK);
    std::vector<ages_vec3> p(q.vertex_count);
    std::vector<uint32_t> node(q.vertex_count), idx(q.index_count);
    std::vector<ages_destruct_submesh> sub(q.submesh_count);
    q.positions = {p.data(), p.size(), sizeof(ages_vec3), 0};
    q.vertex_nodes = {node.data(), node.size(), sizeof(uint32_t), 0};
    q.indices = {idx.data(), idx.size(), sizeof(uint32_t), 0};
    q.submeshes = {sub.data(), sub.size(), sizeof(ages_destruct_submesh), 0};
    CHECK(f.api->builder_render_mesh(f.ctx, b, &q) == AGES_OK);
    *materials_seen = 0;
    for (const auto& s : sub) *materials_seen |= 1u << s.material;
    using Key = std::tuple<uint32_t, float, float, float, float, float, float>;
    std::map<Key, int> edges;
    for (size_t t = 0; t + 2 < idx.size(); t += 3)
        for (int k = 0; k < 3; ++k) {
            const ages_vec3 a = p[idx[t + k]], c = p[idx[t + (k + 1) % 3]];
            if (a.x == c.x && a.y == c.y && a.z == c.z) continue;
            edges[Key{node[idx[t]], a.x, a.y, a.z, c.x, c.y, c.z}] += 1;
        }
    uint32_t open = 0;
    for (const auto& [k, n] : edges) {
        const Key back{std::get<0>(k), std::get<4>(k), std::get<5>(k), std::get<6>(k), std::get<1>(k), std::get<2>(k), std::get<3>(k)};
        const auto it = edges.find(back);
        if (it == edges.end() || it->second != n) ++open;
    }
    return open;
}

std::vector<uint8_t> cook(Fixture& f, ages_destruct_builder b)
{
    ages_destruct_cook_desc c = {};
    CHECK(f.api->default_cook(f.ctx, &c) == AGES_OK);
    std::vector<uint8_t> blob;
    ages_writer w = {&blob, write_vector};
    CHECK(f.api->builder_cook(f.ctx, b, &c, &w) == AGES_OK);
    return blob;
}

std::vector<uint8_t> hollow_voronoi(Fixture& f, uint32_t* leaves, uint32_t* materials, bool cluster)
{
    const Voxels v = hollow_box();
    const ages_destruct_mesh_desc m = v.desc();
    ages_destruct_builder b = {};
    CHECK(f.api->builder_create(f.ctx, &m, &b) == AGES_OK);
    const ages_destruct_fracture_desc d = fracture(AGES_DESTRUCT_FRACTURE_VORONOI, 24, 11);
    ages_destruct_fracture_report report = {};
    CHECK(f.api->builder_fracture(f.ctx, b, &d, &report) == AGES_OK);
    CHECK(!(report.warnings & AGES_DESTRUCT_WARN_CUT_SKIPPED));
    if (cluster) {
        ages_destruct_cluster_desc c = {};
        c.size = sizeof(c);
        c.version = AGES_DESTRUCT_CLUSTER_DESC_VERSION;
        c.cluster_count = 4;
        c.seed = 3;
        CHECK(f.api->builder_cluster(f.ctx, b, &c) == AGES_OK);
    }
    const auto nodes = nodes_of(f, b);
    CHECK(fabs(leaf_volume(nodes) - 56.0) < 56.0 * 1e-4);
    CHECK(nodes[0].flags & AGES_DESTRUCT_NODE_CONCAVE);
    *leaves = 0;
    for (const auto& n : nodes) *leaves += n.child_count == 0;
    CHECK(*leaves >= 12);                  // cells in the cavity can be empty; others can split
    CHECK(open_edges(f, b, materials) == 0);
    auto blob = cook(f, b);
    CHECK(f.api->builder_destroy(f.ctx, b) == AGES_OK);
    return blob;
}

} // namespace

int main()
{
    {
        Fixture f;
        // A box with a closed cavity: 64 - 8 = 56. The cut faces get material 3,
        // the source keeps 0..2.
        uint32_t leaves = 0, materials = 0;
        const auto first = hollow_voronoi(f, &leaves, &materials, false);
        uint32_t again_leaves = 0;
        const auto second = hollow_voronoi(f, &again_leaves, &materials, false);
        CHECK(!first.empty() && first == second);
        CHECK(materials == 0xFu);

        // Planes and bricks through the cavity.
        for (const int32_t method : {AGES_DESTRUCT_FRACTURE_PLANES, AGES_DESTRUCT_FRACTURE_BRICK, AGES_DESTRUCT_FRACTURE_CLUSTERED}) {
            const Voxels v = hollow_box();
            const ages_destruct_mesh_desc m = v.desc();
            ages_destruct_builder b = {};
            CHECK(f.api->builder_create(f.ctx, &m, &b) == AGES_OK);
            ages_destruct_fracture_desc d = fracture(method, 6, 5);
            d.brick_size = {1.3f, 0.7f, 1.1f};
            d.cluster_count = 3;
            d.cluster_radius = 0.8f;
            CHECK(f.api->builder_fracture(f.ctx, b, &d, nullptr) == AGES_OK);
            const auto nodes = nodes_of(f, b);
            CHECK(fabs(leaf_volume(nodes) - 56.0) < 56.0 * 1e-4);
            uint32_t mats = 0;
            CHECK(open_edges(f, b, &mats) == 0);
            CHECK(f.api->builder_destroy(f.ctx, b) == AGES_OK);
        }

        // A U cut across both arms: the base with the arms' feet, and each arm's top.
        {
            const Voxels v = u_shape();
            const ages_destruct_mesh_desc m = v.desc();
            ages_destruct_builder b = {};
            CHECK(f.api->builder_create(f.ctx, &m, &b) == AGES_OK);
            ages_destruct_fracture_desc d = fracture(AGES_DESTRUCT_FRACTURE_PLANES, 0, 1);
            const ages_destruct_plane plane = {{1.5f, 1.5f, 0.5f}, 0, {0, 1, 0}, 0};
            d.planes = {&plane, 1, sizeof(plane), 0};
            ages_destruct_fracture_report report = {};
            CHECK(f.api->builder_fracture(f.ctx, b, &d, &report) == AGES_OK);
            CHECK(report.pieces_created == 3);
            const auto nodes = nodes_of(f, b);
            CHECK(nodes.size() == 4);
            CHECK(fabs(leaf_volume(nodes) - 7.0) < 1e-4);
            uint32_t mats = 0;
            CHECK(open_edges(f, b, &mats) == 0);
            int arms = 0;
            for (const auto& n : nodes)
                if (!n.child_count && fabs(n.volume - 1.5f) < 1e-4f) ++arms;
            CHECK(arms == 2);
            CHECK(f.api->builder_destroy(f.ctx, b) == AGES_OK);
        }

        // Two solids in one mesh: a compound with a part per solid, each fractured.
        {
            const Voxels v = two_cubes();
            const ages_destruct_mesh_desc m = v.desc();
            ages_destruct_builder b = {};
            CHECK(f.api->builder_create(f.ctx, &m, &b) == AGES_OK);
            auto nodes = nodes_of(f, b);
            CHECK(nodes.size() == 3 && nodes[0].child_count == 2);
            CHECK(fabs(nodes[1].volume + nodes[2].volume - 3.0f) < 1e-4f);
            // Only the second part (node 2, the single cube).
            const uint32_t target = fabs(nodes[1].volume - 1.0f) < 1e-4f ? 1u : 2u;
            ages_destruct_fracture_desc d = fracture(AGES_DESTRUCT_FRACTURE_VORONOI, 5, 2);
            d.targets = {&target, 1, sizeof(uint32_t), 0};
            CHECK(f.api->builder_fracture(f.ctx, b, &d, nullptr) == AGES_OK);
            nodes = nodes_of(f, b);
            CHECK(nodes[target].child_count == 5);
            CHECK(nodes[3 - target].child_count == 0);
            CHECK(fabs(leaf_volume(nodes) - 3.0) < 1e-4);
            CHECK(f.api->builder_destroy(f.ctx, b) == AGES_OK);
        }

        // Runtime: the clustered hollow box. The intact body's members are the
        // clusters; each is concave, so the body collides with the pieces' hulls.
        {
            uint32_t n_leaves = 0, mats = 0;
            const auto blob = hollow_voronoi(f, &n_leaves, &mats, true);
            CHECK(f.api->asset_register(f.ctx, 77, blob.data(), blob.size()) == AGES_OK);
            uint32_t count = 0;
            f.api->asset_nodes(f.ctx, 77, nullptr, 0, &count);
            std::vector<ages_destruct_node> nodes(count);
            CHECK(f.api->asset_nodes(f.ctx, 77, nodes.data(), count, &count) == AGES_OK);
            f.make_world();
            const ages_destruct_object o = f.spawn(77);
            const auto ops = f.ops();
            CHECK(ops.size() == 1 && ops[0].kind == AGES_DESTRUCT_OP_BODY_CREATE);
            // A leaf cooked with convex parts collides with one shape per part.
            uint32_t want = 0;
            for (const auto& n : nodes)
                if (!n.child_count) want += n.hull_part_count >= 2 ? n.hull_part_count : 1u;
            CHECK(ops[0].shape_count == want && want > n_leaves);
            std::vector<ages_destruct_body_shape> shapes(ops[0].shape_count);
            CHECK(f.api->body_shapes(f.ctx, f.world, ops[0].body, shapes.data(), ops[0].shape_count, &count) == AGES_OK);
            bool all_leaves = true;
            for (uint32_t k = 0; k < shapes.size(); ++k) {
                const auto& n = nodes[shapes[k].node];
                all_leaves = all_leaves && n.child_count == 0;
                CHECK(n.hull_part_count < 2 || (shapes[k].flags & AGES_DESTRUCT_SHAPE_PART_HULL));
                const uint32_t part = AGES_DESTRUCT_SHAPE_PART(shapes[k].flags);
                const uint32_t expect = k && shapes[k - 1].node == shapes[k].node ? AGES_DESTRUCT_SHAPE_PART(shapes[k - 1].flags) + 1 : 0u;
                CHECK(part == expect);
            }
            CHECK(all_leaves);
            // A hit on a piece's shape strains its cluster (a member) and breaks it off.
            f.hit(ops[0].body, 0, 1e9f);
            f.step();
            ages_destruct_object_info info = {};
            info.size = sizeof(info);
            info.version = AGES_DESTRUCT_OBJECT_INFO_VERSION;
            CHECK(f.api->object_info(f.ctx, f.world, o, &info) == AGES_OK);
            CHECK(info.released_count >= 1);
            CHECK(f.api->object_destroy(f.ctx, f.world, o) == AGES_OK);
            f.ops();
        }
    }
    return finish("fracture_concave");
}
