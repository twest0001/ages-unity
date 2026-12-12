// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A 4-thread parallel_for gives the same bytes as a serial run, and a PARALLEL
// call next to a serial one on another mesh does too.
#include <thread>

#include "test_geom.hpp"

namespace {

struct Result {
    Exported mesh;
    std::vector<float> winding;
    std::vector<ages_geom_ray_hit> hits;
    ages_geom_mesh_check shape{};

    bool operator==(const Result& o) const
    {
        const auto same = [](const auto& a, const auto& b) {
            return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0;
        };
        return mesh == o.mesh && same(winding, o.winding) && same(hits, o.hits) && shape.area == o.shape.area &&
               shape.volume == o.shape.volume && shape.problems == o.shape.problems;
    }
};

ages_geom_exec exec_with(uint32_t flags)
{
    ages_geom_exec e{};
    e.size = sizeof(e);
    e.version = AGES_GEOM_EXEC_VERSION;
    e.flags = flags;
    return e;
}

// Import, build and query. Table calls only, so two of these may run at once on
// their own meshes and spatials.
void run(Geom& g, const Arrays& arrays, ages_geom_mesh m, ages_geom_spatial s, uint32_t flags, Result& out)
{
    const ages_geom_exec exec = exec_with(flags);
    const ages_geom_mesh_desc d = arrays.desc();
    CHECK(g.api->mesh_set_arrays(g.ctx, m, &d, &exec) == AGES_OK);
    CHECK(g.api->spatial_build(g.ctx, s, &exec) == AGES_OK);

    std::vector<ages_vec3> points;
    std::vector<ages_geom_ray> rays;
    Rng rng(11);
    for (int i = 0; i < 500; ++i) {
        points.push_back({rng.range(-2, 2), rng.range(-2, 2), rng.range(-2, 2)});
        const ages_vec3 o = {rng.range(-3, 3), rng.range(-3, 3), 3};
        rays.push_back({o, 0, {0, 0, -1}, 0});
    }
    out.winding.assign(points.size(), 0);
    out.hits.assign(rays.size(), ages_geom_ray_hit{});
    ages_geom_query_batch b{};
    b.size = sizeof(b);
    b.version = AGES_GEOM_QUERY_BATCH_VERSION;
    b.spatial = s;
    b.kind = AGES_GEOM_QUERY_WINDING;
    b.input = cview_of(points);
    b.output = view_of(out.winding);
    CHECK(g.api->query_range(g.ctx, &b, 0, 500, 0) == AGES_OK);
    b.kind = AGES_GEOM_QUERY_RAY_NEAREST;
    b.input = cview_of(rays);
    b.output = view_of(out.hits);
    CHECK(g.api->query_range(g.ctx, &b, 0, 500, 0) == AGES_OK);
}

void finish(Geom& g, ages_geom_mesh m, Result& out)
{
    out.mesh = export_mesh(g, m);
    out.shape = g.inspect(m, AGES_GEOM_CHECK_SELF_INTERSECTIONS);
}

}  // namespace

int main()
{
    Geom g(4);
    const Arrays arrays = rich_arrays(g, 120, 160);
    ages_geom_mesh m[2] = {g.mesh(), g.mesh()};
    ages_geom_spatial s[2] = {};
    for (int i = 0; i < 2; ++i) CHECK(g.api->spatial_create(g.ctx, m[i], AGES_GEOM_SPATIAL_WINDING, &s[i]) == AGES_OK);

    Result serial;
    run(g, arrays, m[0], s[0], 0, serial);
    finish(g, m[0], serial);
    CHECK(g.host.parallel_calls.load() == 0);

    Result parallel;
    run(g, arrays, m[1], s[1], AGES_GEOM_EXEC_PARALLEL, parallel);
    finish(g, m[1], parallel);
    CHECK(g.host.parallel_calls.load() > 0);
    CHECK(parallel == serial);

    for (int round = 0; round < 3; ++round) {
        Result a, b;
        std::thread other([&] { run(g, arrays, m[1], s[1], 0, b); });
        run(g, arrays, m[0], s[0], AGES_GEOM_EXEC_PARALLEL, a);
        other.join();
        finish(g, m[0], a);
        finish(g, m[1], b);
        CHECK(a == serial && b == serial);
    }

    g.close();
    CHECK(g.host.errors_logged.load() == 0);
    std::printf("AGES-PASS geom parallel\n");
    return 0;
}
