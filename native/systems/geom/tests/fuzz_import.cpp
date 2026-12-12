// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// 100k mutated mesh descriptions: every one is rejected or gives a valid mesh.
// A first argument overrides the count.
#include <cstdlib>

#include "test_geom.hpp"

namespace {

float any_float(Rng& rng)
{
    switch (rng.below(8)) {
    case 0: return NAN;
    case 1: return INFINITY;
    case 2: return 1e38f;
    case 3: return -0.0f;
    case 4: return 0.0f;
    default: return rng.range(-2, 2);
    }
}

void mutate(Arrays& a, Rng& rng)
{
    const uint32_t n = static_cast<uint32_t>(a.positions.size());
    switch (rng.below(7)) {
    case 0:
        if (!a.indices.empty()) a.indices[rng.below((uint32_t)a.indices.size())] = rng.below(n + 2);
        break;
    case 1:
        if (!a.indices.empty()) a.indices[rng.below((uint32_t)a.indices.size())] = rng.next();
        break;
    case 2: a.positions[rng.below(n)].x = any_float(rng); break;
    case 3: a.positions[rng.below(n)] = a.positions[rng.below(n)]; break;  // coincident
    case 4:
        if (!a.normals.empty()) a.normals[rng.below((uint32_t)a.normals.size())].y = any_float(rng);
        if (!a.uvs[0].empty()) a.uvs[0][rng.below((uint32_t)a.uvs[0].size())] = any_float(rng);
        break;
    case 5:
        // Extra triangles on existing edges (non-manifold, duplicates).
        for (int i = 0; i < 3; ++i) a.indices.push_back(rng.below(n));
        if (!a.material_ids.empty()) a.material_ids.push_back((int32_t)rng.next());
        if (!a.groups.empty()) a.groups.push_back((int32_t)rng.next());
        break;
    default:
        if (!a.material_ids.empty()) a.material_ids[rng.below((uint32_t)a.material_ids.size())] = (int32_t)rng.next();
        break;
    }
}

// Corrupts the description itself, keeping every view inside its array.
void mutate_desc(ages_geom_mesh_desc& d, Rng& rng)
{
    ages_cview* views[] = {&d.positions, &d.indices, &d.normals, &d.tangents, &d.colors,
                           &d.uvs[0],    &d.material_ids, &d.groups};
    ages_cview& v = *views[rng.below(8)];
    switch (rng.below(8)) {
    case 0: v.data = nullptr; break;
    case 1: v.count = rng.below((uint32_t)v.count + 1); break;
    case 2: v.stride = 0; break;
    case 3: d.flags = rng.below(16); break;
    case 4: d.index_format = (int32_t)rng.below(3); break;
    case 5: d.uv_layer_count = rng.below(12); break;
    case 6: d.weld_tolerance = any_float(rng); break;
    default: d.size = rng.below(2) ? 0 : d.size; break;
    }
}

}  // namespace

int main(int argc, char** argv)
{
    const int iterations = argc > 1 ? std::atoi(argv[1]) : 100000;
    Geom g;
    g.host.quiet = true;
    const Arrays base = rich_arrays(g, 3, 4);
    const ages_geom_mesh m = g.mesh();
    Rng rng(1);
    int accepted = 0;
    for (int i = 0; i < iterations; ++i) {
        Arrays a = base;
        for (uint32_t k = rng.below(4); k; --k) mutate(a, rng);
        // u16 indices read the same array at half the width.
        ages_geom_mesh_desc d = a.desc();
        d.flags = rng.below(8);
        d.weld_tolerance = 0.05f;
        if (rng.below(4) == 0) mutate_desc(d, rng);
        const ages_result r = g.api->mesh_set_arrays(g.ctx, m, &d, nullptr);
        if (r < 0) continue;
        ++accepted;
        const ages_geom_mesh_check report = g.inspect(m);
        CHECK(!(report.problems & AGES_GEOM_PROBLEM_INVALID));
        if (i % 97 == 0) export_mesh(g, m, AGES_GEOM_EXPORT_BY_MATERIAL);
    }
    CHECK(accepted > iterations / 10);
    g.close();
    CHECK(g.host.errors_logged.load() == 0);
    std::printf("AGES-PASS geom fuzz_import (%d of %d accepted)\n", accepted, iterations);
    return 0;
}
