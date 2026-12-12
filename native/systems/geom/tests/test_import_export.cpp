// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Import then export reproduces the input; welding, non-manifold splitting,
// degenerate triangles, u16 indices and strides.
#include <algorithm>
#include <array>

#include "test_geom.hpp"

namespace {

// Every attribute of one triangle corner, then of a whole triangle rotated to a
// canonical start, so that two meshes compare as sets.
using Corner = std::array<float, 3 + 3 + 4 + 4 + 6>;
using Triangle = std::array<float, 1 + 3 * std::tuple_size<Corner>::value>;

template <class Mesh>
std::vector<Triangle> triangles(const Mesh& m, const std::vector<int32_t>& material_per_triangle)
{
    std::vector<Triangle> out;
    for (size_t t = 0; t < m.indices.size() / 3; ++t) {
        Corner c[3];
        for (int k = 0; k < 3; ++k) {
            const uint32_t v = m.indices[3 * t + k];
            float* w = c[k].data();
            const auto put = [&w](const float* src, int n) {
                for (int i = 0; i < n; ++i) *w++ = src[i];
            };
            put(&m.positions[v].x, 3);
            put(&m.normals[v].x, 3);
            put(&m.tangents[4 * v], 4);
            put(&m.colors[4 * v], 4);
            for (int l = 0; l < 3; ++l) put(&m.uvs[l][2 * v], 2);
        }
        const int first = static_cast<int>(std::min_element(c, c + 3) - c);
        Triangle tri;
        tri[0] = static_cast<float>(material_per_triangle[t]);
        for (int k = 0; k < 3; ++k)
            std::copy(c[(first + k) % 3].begin(), c[(first + k) % 3].end(), tri.begin() + 1 + k * c[0].size());
        out.push_back(tri);
    }
    std::sort(out.begin(), out.end());
    return out;
}

ages_result set_arrays(Geom& g, ages_geom_mesh m, const ages_geom_mesh_desc& d, ages_geom_report* report = nullptr)
{
    ages_geom_exec exec{};
    exec.size = sizeof(exec);
    exec.version = AGES_GEOM_EXEC_VERSION;
    exec.report = report;
    if (report) {
        *report = {};
        report->size = sizeof(*report);
        report->version = AGES_GEOM_REPORT_VERSION;
    }
    return g.api->mesh_set_arrays(g.ctx, m, &d, &exec);
}

void round_trip(Geom& g)
{
    const Arrays in = rich_arrays(g);
    const ages_geom_mesh m = g.mesh();
    ages_geom_report report{};
    CHECK(set_arrays(g, m, in.desc(), &report) == AGES_OK && report.warnings == 0);
    const ages_geom_mesh_info info = g.info(m);
    CHECK(info.uv_layer_count == 3);
    CHECK(info.attributes == (AGES_GEOM_ATTR_NORMALS | AGES_GEOM_ATTR_TANGENTS | AGES_GEOM_ATTR_COLORS |
                              AGES_GEOM_ATTR_MATERIAL_IDS | AGES_GEOM_ATTR_GROUPS));
    // Welded into a closed sphere.
    const ages_geom_mesh_check shape = g.inspect(m);
    CHECK(shape.problems == 0 && shape.volume > 3.9);

    const Exported out = export_mesh(g, m, AGES_GEOM_EXPORT_BY_MATERIAL | AGES_GEOM_EXPORT_SOURCE_IDS);
    CHECK(out.submeshes.size() == 4);
    std::vector<int32_t> out_materials;
    for (const ages_geom_submesh& s : out.submeshes) {
        CHECK(s.first_index == 3 * out_materials.size());
        out_materials.insert(out_materials.end(), s.index_count / 3, s.material_id);
    }
    CHECK(out_materials.size() == in.material_ids.size());
    CHECK(triangles(out, out_materials) == triangles(in, in.material_ids));
    // The same tuples as the input: no vertex split or merged.
    CHECK(out.positions.size() == in.positions.size());
    for (size_t t = 0; t < out.source_triangle.size(); ++t)
        CHECK(in.material_ids[out.source_triangle[t]] == out_materials[t]);
}

void welding(Geom& g)
{
    // Two triangles sharing an edge, given as six separate vertices; one is
    // nudged.
    Arrays a;
    a.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1.0001f, 0}};
    a.indices = {0, 1, 2, 3, 4, 5};
    const ages_geom_mesh m = g.mesh();
    CHECK(set_arrays(g, m, a.desc()) == AGES_OK);
    CHECK(g.info(m).vertex_count == 5);
    CHECK(set_arrays(g, m, a.desc(AGES_GEOM_IMPORT_NO_WELD)) == AGES_OK);
    CHECK(g.info(m).vertex_count == 6);
    ages_geom_mesh_desc d = a.desc(AGES_GEOM_IMPORT_WELD_TOLERANCE);
    d.weld_tolerance = 0.001f;
    CHECK(set_arrays(g, m, d) == AGES_OK);
    CHECK(g.info(m).vertex_count == 4 && g.info(m).edge_count == 5);

    // u16 indices and interleaved positions.
    struct Vertex {
        ages_vec3 position;
        float pad[2];
    };
    std::vector<Vertex> vertices;
    for (const ages_vec3& p : a.positions) vertices.push_back({p, {7, 7}});
    const std::vector<uint16_t> small = {0, 1, 2, 3, 4, 5};
    d = a.desc();
    d.positions = cview_of(vertices);
    d.indices = cview_of(small);
    d.index_format = AGES_GEOM_INDEX_U16;
    CHECK(set_arrays(g, m, d) == AGES_OK);
    CHECK(g.info(m).vertex_count == 5 && g.info(m).triangle_count == 2);
}

void bad_input(Geom& g)
{
    // Three triangles on one edge.
    Arrays a;
    a.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}};
    a.indices = {0, 1, 2, 1, 0, 3, 0, 1, 4};
    const ages_geom_mesh m = g.mesh();
    ages_geom_report report{};
    CHECK(set_arrays(g, m, a.desc(), &report) == AGES_GEOM_PARTIAL);
    CHECK(report.warnings == AGES_GEOM_WARN_NONMANIFOLD_SPLIT);
    CHECK(g.info(m).triangle_count == 3);
    CHECK(!(g.inspect(m).problems & AGES_GEOM_PROBLEM_INVALID));

    const uint64_t stamp = g.info(m).change_stamp;
    a.indices = {0, 1, 2, 0, 0, 3};
    CHECK(set_arrays(g, m, a.desc()) == AGES_ERR_INVALID_ARG);
    a.indices = {0, 1, 99};
    CHECK(set_arrays(g, m, a.desc()) == AGES_ERR_INVALID_ARG);
    a.indices = {0, 1};
    CHECK(set_arrays(g, m, a.desc()) == AGES_ERR_INVALID_ARG);
    CHECK(g.info(m).change_stamp == stamp);
    a.indices = {0, 1, 2, 0, 0, 3};
    CHECK(set_arrays(g, m, a.desc(AGES_GEOM_IMPORT_SKIP_DEGENERATE), &report) == AGES_GEOM_PARTIAL);
    CHECK(report.warnings == AGES_GEOM_WARN_DEGENERATE_SKIPPED && g.info(m).triangle_count == 1);

    // A set cancel flag changes nothing.
    const int32_t cancel = 1;
    ages_geom_exec exec{};
    exec.size = sizeof(exec);
    exec.version = AGES_GEOM_EXEC_VERSION;
    exec.cancel = &cancel;
    a.indices = {0, 1, 2};
    const ages_geom_mesh_desc d = a.desc();
    CHECK(g.api->mesh_set_arrays(g.ctx, m, &d, &exec) == AGES_GEOM_ERR_CANCELLED);
    CHECK(g.info(m).triangle_count == 1);

    // Exporting a layer the mesh lacks.
    ages_geom_export_desc want{};
    want.size = sizeof(want);
    want.version = AGES_GEOM_EXPORT_DESC_VERSION;
    want.flags = AGES_GEOM_EXPORT_COLORS;
    ages_geom_export_counts counts{};
    counts.size = sizeof(counts);
    counts.version = AGES_GEOM_EXPORT_COUNTS_VERSION;
    CHECK(g.api->mesh_export_counts(g.ctx, m, &want, &counts) == AGES_ERR_STATE);
}

}  // namespace

int main()
{
    Geom g;
    round_trip(g);
    welding(g);
    bad_input(g);
    g.close();
    CHECK(g.host.errors_logged.load() == 0);
    std::printf("AGES-PASS geom import_export\n");
    return 0;
}
