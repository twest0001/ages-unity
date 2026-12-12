// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Every surface op on degenerate, huge, tiny and non-finite input: any result
// code, but no crash, a valid mesh, and no change when the call failed.
#include "surface_common.hpp"

#include <float.h>

using namespace surface_test;

namespace {

// Appends one triangle with per-corner planar UVs and a fixed normal.
void add(TriMesh& m, int a, int b, int c)
{
    m.triangle(a, b, c);
    const int corners[3] = {a, b, c};
    for (int v : corners) m.corner({0, 0, 1}, m.positions[v].x, m.positions[v].y);
}

TriMesh scaled(TriMesh m, double s)
{
    for (Vec& p : m.positions) p = {p.x * s, p.y * s, p.z * s};
    return m;
}

std::vector<std::pair<const char*, TriMesh>> meshes()
{
    std::vector<std::pair<const char*, TriMesh>> out;
    TriMesh one;
    one.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    add(one, 0, 1, 2);
    out.push_back({"one triangle", one});

    TriMesh bowtie;
    bowtie.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, -1, 0}};
    add(bowtie, 0, 1, 2);
    add(bowtie, 0, 3, 4);
    out.push_back({"bowtie", bowtie});

    TriMesh point;
    point.positions = {{2, 2, 2}, {2, 2, 2}, {2, 2, 2}, {2, 2, 2}};
    add(point, 0, 1, 2);
    add(point, 2, 1, 3);
    out.push_back({"all points coincide", point});

    TriMesh line;
    line.positions = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {3, 0, 0}};
    add(line, 0, 1, 2);
    add(line, 2, 1, 3);
    out.push_back({"collinear", line});

    TriMesh two_sided;
    two_sided.positions = one.positions;
    two_sided.positions.insert(two_sided.positions.end(), one.positions.begin(), one.positions.end());
    add(two_sided, 0, 1, 2);
    add(two_sided, 3, 5, 4);  // the same triangle facing the other way
    out.push_back({"two sided", two_sided});

    out.push_back({"huge", scaled(cube(), 1e30)});
    out.push_back({"tiny", scaled(cube(), 1e-30)});
    out.push_back({"far from origin", cube()});
    for (Vec& p : out.back().second.positions) p.x += 1e12;

    TriMesh bad_uv = sphere(4);
    for (size_t i = 0; i < bad_uv.uvs.size(); i += 17) bad_uv.uvs[i] = NAN;
    for (size_t i = 0; i < bad_uv.normals.size(); i += 13) bad_uv.normals[i] = INFINITY;
    out.push_back({"non-finite uvs and normals", bad_uv});

    TriMesh huge_uv = sphere(4);
    for (float& v : huge_uv.uvs) v *= 1e37f;
    out.push_back({"huge uvs", huge_uv});
    return out;
}

}  // namespace

int main()
{
    Fixture f;
    for (const auto& entry : meshes()) {
        std::printf("%s:", entry.first);
        auto run = [&](const char* name, auto op) {
            const ages_geom_mesh handle = f.create(entry.second);
            const std::vector<uint8_t> before = dump(f.get(handle));
            std::printf(" %s", name);
            std::fflush(stdout);
            const ages_result r = op(handle);
            std::printf("=%d", (int)r);
            CHECK(f.get(handle).CheckValidity(FDynamicMesh3::FValidityOptions::Permissive()));
            if (r < 0) CHECK(dump(f.get(handle)) == before);
            CHECK(f.api->mesh_destroy(f.ctx, handle) == AGES_OK);
        };

        for (int quadric = 0; quadric < 4; ++quadric) {
            run("simplify", [&](ages_geom_mesh m) {
                auto o = options<ages_geom_simplify_opts>(AGES_GEOM_SIMPLIFY_OPTS_VERSION);
                o.mesh = m;
                o.quadric = quadric;
                o.target = quadric == 3 ? AGES_GEOM_SIMPLIFY_MAX_ERROR : AGES_GEOM_SIMPLIFY_TRIANGLES;
                o.target_count = 1;
                o.max_error = 1.0;
                return f.api->op_simplify(f.ctx, &o, nullptr);
            });
        }
        for (uint32_t flags : {0u, (uint32_t)AGES_GEOM_REMESH_QUEUE}) {
            run("remesh", [&](ages_geom_mesh m) {
                auto o = options<ages_geom_remesh_opts>(AGES_GEOM_REMESH_OPTS_VERSION);
                o.mesh = m;
                o.flags = flags;
                o.passes = 3;
                return f.api->op_remesh(f.ctx, &o, nullptr);
            });
        }
        for (int mode = AGES_GEOM_NORMALS_KEEP_TOPOLOGY; mode <= AGES_GEOM_NORMALS_SPLIT_GROUPS; ++mode) {
            run("normals", [&](ages_geom_mesh m) {
                auto o = options<ages_geom_normals_opts>(AGES_GEOM_NORMALS_OPTS_VERSION);
                o.mesh = m;
                o.topology = mode;
                return f.api->op_normals(f.ctx, &o, nullptr);
            });
        }
        for (int method = 0; method < 3; ++method) {
            run("tangents", [&](ages_geom_mesh m) {
                auto o = options<ages_geom_tangents_opts>(AGES_GEOM_TANGENTS_OPTS_VERSION);
                o.mesh = m;
                o.method = method;
                return f.api->op_tangents(f.ctx, &o, nullptr);
            });
        }
        for (int method = AGES_GEOM_UNWRAP_ATLAS; method <= AGES_GEOM_UNWRAP_BOX; ++method) {
            for (uint32_t flags : {0u, (uint32_t)(AGES_GEOM_UNWRAP_USE_INPUT_UVS | AGES_GEOM_UNWRAP_NO_PACK)}) {
                run("unwrap", [&](ages_geom_mesh m) {
                    auto o = options<ages_geom_unwrap_opts>(AGES_GEOM_UNWRAP_OPTS_VERSION);
                    o.mesh = m;
                    o.method = method;
                    o.flags = flags;
                    o.resolution = 64;
                    return f.api->op_unwrap(f.ctx, &o, nullptr);
                });
            }
        }
        for (uint32_t flags : {0u, (uint32_t)AGES_GEOM_PACK_PRESERVE_SCALE, (uint32_t)AGES_GEOM_PACK_TEXEL_RATIO}) {
            run("pack", [&](ages_geom_mesh m) {
                auto o = options<ages_geom_pack_opts>(AGES_GEOM_PACK_OPTS_VERSION);
                o.mesh = m;
                o.flags = flags;
                o.resolution = 64;
                return f.api->op_pack_uvs(f.ctx, &o, nullptr);
            });
        }
        std::printf("\n");
    }
    std::printf("AGES-PASS geom surface robust\n");
    return 0;
}
