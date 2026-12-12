// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Primitives are the same solid in any host space (DESIGN 8.3): a Z-up
// left-handed space, a Y-up left-handed one and a Y-up right-handed one.
#include "test_geom.hpp"

namespace {

struct Space {
    const char* name;
    ages_vec3 up, forward, right;
    int32_t handedness;
};

}  // namespace

int main()
{
    const Space spaces[] = {
        {"z-up lh", {0, 0, 1}, {1, 0, 0}, {0, 1, 0}, AGES_HANDED_LEFT},
        {"y-up lh", {0, 1, 0}, {0, 0, 1}, {1, 0, 0}, AGES_HANDED_LEFT},
        {"y-up rh", {0, 1, 0}, {0, 0, -1}, {1, 0, 0}, AGES_HANDED_RIGHT},
    };
    const int32_t kinds[] = {AGES_GEOM_PRIM_BOX,   AGES_GEOM_PRIM_SPHERE, AGES_GEOM_PRIM_CAPSULE,
                             AGES_GEOM_PRIM_CYLINDER, AGES_GEOM_PRIM_PLANE, AGES_GEOM_PRIM_DISC,
                             AGES_GEOM_PRIM_BOX_SPHERE};

    std::vector<double> volumes, areas;
    for (const Space& s : spaces) {
        Geom g;
        g.host.space.up = s.up;
        g.host.space.forward = s.forward;
        g.host.space.right = s.right;
        g.host.space.handedness = s.handedness;
        const ages_geom_mesh m = g.mesh();
        size_t at = 0;
        for (int32_t kind : kinds) {
            // A different size per axis, so that a swapped axis shows.
            const ages_vec3 extents = kind == AGES_GEOM_PRIM_BOX || kind == AGES_GEOM_PRIM_PLANE
                                          ? ages_vec3{2, 3, 4}
                                          : ages_vec3{1, 3, 0};
            CHECK(g.primitive(m, kind, extents) == AGES_OK);
            const ages_geom_mesh_check report = g.inspect(m);
            const bool flat = kind == AGES_GEOM_PRIM_PLANE || kind == AGES_GEOM_PRIM_DISC;
            if (!flat) CHECK(report.volume > 0);
            if (volumes.size() <= at) {
                volumes.push_back(report.volume);
                areas.push_back(report.area);
            } else {
                CHECK(std::fabs(volumes[at] - report.volume) < 1e-5);
                CHECK(std::fabs(areas[at] - report.area) < 1e-5);
            }
            ++at;

            // Size along each host axis.
            const Exported e = export_mesh(g, m);
            float up = 0, forward = 0, right = 0;
            for (const ages_vec3& p : e.positions) {
                up = std::fmax(up, std::fabs(dot(p, s.up)));
                forward = std::fmax(forward, std::fabs(dot(p, s.forward)));
                right = std::fmax(right, std::fabs(dot(p, s.right)));
            }
            const auto is = [](float a, float b) { return std::fabs(a - b) < 0.02f; };
            switch (kind) {
            case AGES_GEOM_PRIM_BOX: CHECK(is(right, 1) && is(up, 1.5f) && is(forward, 2)); break;
            case AGES_GEOM_PRIM_PLANE: CHECK(is(right, 1) && is(up, 0) && is(forward, 2)); break;
            case AGES_GEOM_PRIM_SPHERE:
            case AGES_GEOM_PRIM_BOX_SPHERE: CHECK(is(right, 1) && is(up, 1) && is(forward, 1)); break;
            case AGES_GEOM_PRIM_CAPSULE: CHECK(is(right, 1) && is(up, 2.5f) && is(forward, 1)); break;
            case AGES_GEOM_PRIM_CYLINDER: CHECK(is(right, 1) && is(up, 1.5f) && is(forward, 1)); break;
            case AGES_GEOM_PRIM_DISC: CHECK(is(right, 1) && is(up, 0) && is(forward, 1)); break;
            }
            // Flat shapes face up. Faces point along cross(b - a, c - a) in
            // every space (the host's AB_AC facing).
            for (size_t i = 0; i + 2 < e.indices.size(); i += 3) {
                const ages_vec3 a = e.positions[e.indices[i]];
                const ages_vec3 n = cross(sub(e.positions[e.indices[i + 1]], a), sub(e.positions[e.indices[i + 2]], a));
                if (dot(n, n) < 1e-12f) continue;
                if (flat) CHECK(dot(n, s.up) > 0);
                CHECK(dot(n, e.normals[e.indices[i]]) > 0);
            }
        }
        g.close();
    }
    std::printf("AGES-PASS geom space_invariance\n");
    return 0;
}
