// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Every primitive: valid, closed where it should be, outward, with its normals
// on the outside and its volume or area close to the analytic value.
#include "test_geom.hpp"

namespace {

struct Case {
    const char* name;
    int32_t kind;
    ages_vec3 extents;
    bool closed;
    double volume;  // closed shapes
    double area;
};

const double kPi = 3.14159265358979323846;

void near(double got, double want, double tolerance, const char* name, const char* what)
{
    if (std::fabs(got - want) <= tolerance * std::fabs(want)) return;
    std::fprintf(stderr, "FAIL %s %s: got %g want %g\n", name, what, got, want);
    std::exit(1);
}

// Host facing (AB_AC): faces point along cross(b - a, c - a), and the vertex
// normals agree.
void check_facing(const Exported& e)
{
    for (size_t i = 0; i + 2 < e.indices.size(); i += 3) {
        const ages_vec3 a = e.positions[e.indices[i]], b = e.positions[e.indices[i + 1]],
                        c = e.positions[e.indices[i + 2]];
        const ages_vec3 n = cross(sub(b, a), sub(c, a));
        if (dot(n, n) < 1e-12f) continue;
        for (int k = 0; k < 3; ++k) CHECK(dot(n, e.normals[e.indices[i + k]]) > 0);
    }
}

}  // namespace

int main()
{
    Geom g;
    const double r = 1.5, h = 2.0;
    const Case cases[] = {
        {"box", AGES_GEOM_PRIM_BOX, {2, 3, 4}, true, 24, 52},
        {"sphere", AGES_GEOM_PRIM_SPHERE, {1.5f, 0, 0}, true, 4.0 / 3.0 * kPi * r * r * r, 4 * kPi * r * r},
        {"capsule", AGES_GEOM_PRIM_CAPSULE, {1.5f, 2, 0}, true, kPi * r * r * h + 4.0 / 3.0 * kPi * r * r * r,
         2 * kPi * r * h + 4 * kPi * r * r},
        {"cylinder", AGES_GEOM_PRIM_CYLINDER, {1.5f, 2, 0}, true, kPi * r * r * h, 2 * kPi * r * h + 2 * kPi * r * r},
        {"plane", AGES_GEOM_PRIM_PLANE, {2, 0, 3}, false, 0, 6},
        {"disc", AGES_GEOM_PRIM_DISC, {1.5f, 0, 0}, false, 0, kPi * r * r},
        {"box_sphere", AGES_GEOM_PRIM_BOX_SPHERE, {1.5f, 0, 0}, true, 4.0 / 3.0 * kPi * r * r * r, 4 * kPi * r * r},
    };

    const ages_geom_mesh m = g.mesh();
    for (const Case& c : cases) {
        for (uint32_t steps = 0; steps <= 6; steps += 3) {
            CHECK(g.primitive(m, c.kind, c.extents, steps, steps, steps) == AGES_OK);
            const ages_geom_mesh_check report = g.inspect(m, AGES_GEOM_CHECK_SELF_INTERSECTIONS);
            const uint32_t expected = c.closed ? 0u : AGES_GEOM_PROBLEM_OPEN;
            if (report.problems != expected || report.components != 1) {
                std::fprintf(stderr, "FAIL %s steps %u: problems %u, components %d\n", c.name, steps, report.problems,
                             report.components);
                return 1;
            }
            if (c.closed) CHECK(report.volume > 0);
            check_facing(export_mesh(g, m));
        }
        // The default tessellation is close to the shape.
        CHECK(g.primitive(m, c.kind, c.extents) == AGES_OK);
        const ages_geom_mesh_check report = g.inspect(m);
        if (c.closed) near(report.volume, c.volume, 0.02, c.name, "volume");
        near(report.area, c.area, 0.02, c.name, "area");

        const ages_geom_mesh_info info = g.info(m);
        CHECK(info.uv_layer_count == 1);
        CHECK((info.attributes & AGES_GEOM_ATTR_NORMALS) && (info.attributes & AGES_GEOM_ATTR_MATERIAL_IDS));
        // Centred on the origin.
        CHECK(std::fabs(info.bounds_min.x + info.bounds_max.x) < 0.02f);
        CHECK(std::fabs(info.bounds_min.y + info.bounds_max.y) < 0.02f);
        CHECK(std::fabs(info.bounds_min.z + info.bounds_max.z) < 0.02f);
    }

    // Extents name right, up, forward (here x, y, z).
    CHECK(g.primitive(m, AGES_GEOM_PRIM_BOX, {2, 3, 4}) == AGES_OK);
    ages_geom_mesh_info info = g.info(m);
    CHECK(info.bounds_max.x == 1.0f && info.bounds_max.y == 1.5f && info.bounds_max.z == 2.0f);
    CHECK(info.triangle_count == 12 && info.vertex_count == 8);

    // Flags and material.
    CHECK(g.primitive(m, AGES_GEOM_PRIM_BOX, {1, 1, 1}, 0, 0, 0,
                      AGES_GEOM_PRIM_NO_UVS | AGES_GEOM_PRIM_NO_NORMALS | AGES_GEOM_PRIM_FACE_GROUPS, 5) == AGES_OK);
    info = g.info(m);
    CHECK(info.uv_layer_count == 0 && !(info.attributes & AGES_GEOM_ATTR_NORMALS));
    CHECK(g.inspect(m).problems == 0);  // with no UV or normal layer at all

    // Bad input leaves the mesh alone.
    const uint64_t stamp = info.change_stamp;
    CHECK(g.primitive(m, 99, {1, 1, 1}) == AGES_ERR_INVALID_ARG);
    CHECK(g.primitive(m, AGES_GEOM_PRIM_BOX, {0, 1, 1}) == AGES_ERR_INVALID_ARG);
    CHECK(g.primitive(m, AGES_GEOM_PRIM_SPHERE, {NAN, 0, 0}) == AGES_ERR_INVALID_ARG);
    CHECK(g.primitive(m, AGES_GEOM_PRIM_BOX, {1, 1, 1}, 1u << 30) == AGES_GEOM_ERR_TOO_LARGE);
    CHECK(g.primitive(m, AGES_GEOM_PRIM_SPHERE, {1, 0, 0}, 1u << 19, 1u << 19) == AGES_GEOM_ERR_TOO_LARGE);
    CHECK(g.info(m).change_stamp == stamp);

    g.close();
    CHECK(g.host.errors_logged.load() == 0);
    std::printf("AGES-PASS geom primitives\n");
    return 0;
}
