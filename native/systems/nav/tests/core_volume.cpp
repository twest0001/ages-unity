// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A NONE-area volume cuts the navmesh: points inside it are not on the mesh and paths go around it.
#include "nav_test.hpp"

namespace {

float path_length(test::Fixture& fx, ages_nav_world w, ages_vec3 a, ages_vec3 b)
{
    ages_nav_path_query q = {};
    q.start = a;
    q.end = b;
    ages_nav_path_result r = {};
    std::vector<ages_nav_path_point> points(AGES_NAV_MAX_PATH_POINTS);
    ages_nav_path_batch batch = {};
    batch.size = sizeof(batch);
    batch.version = AGES_NAV_STRUCT_VERSION;
    batch.queries = test::cview(&q, 1);
    batch.results = test::view(&r, 1);
    batch.points = test::view(points.data(), points.size());
    CHECK(fx.api->query_paths(fx.ctx, w, &batch, 0, 1, 0) == AGES_OK);
    CHECK(r.status == AGES_NAV_QUERY_OK);
    return r.length;
}

void wall_cuts_the_mesh()
{
    test::Fixture fx;
    const ages_nav_world w = fx.world();
    // A wall 0.6 m thick and 10 m long across the straight line, 2 m of it above the ground.
    ages_nav_area_volume wall = {};
    wall.center = fx.host.at(0, 0, 1);
    wall.half_extents = {0.3f, 2.0f, 5.0f};  // right, up, forward (Y-up left-handed host)
    wall.rot = {0, 0, 0, 1};
    wall.area = AGES_NAV_AREA_NONE;
    const ages_nav_build_result built = fx.build_ground(w, 10.0, &wall, 1);
    CHECK(built.tiles_built > 0 && built.tiles_failed == 0);
    ages_nav_point_query pq = {};
    pq.position = fx.host.at(0, 0, 0);
    pq.extents = fx.host.at(0.2, 0.2, 1.0);  // (forward, right, up)
    ages_nav_point_result pr = {};
    ages_nav_batch pb = {};
    pb.size = sizeof(pb);
    pb.version = AGES_NAV_STRUCT_VERSION;
    pb.queries = test::cview(&pq, 1);
    pb.results = test::view(&pr, 1);
    CHECK(fx.api->query_points(fx.ctx, w, &pb, 0, 1, 0) == AGES_OK);
    CHECK(pr.status == AGES_NAV_QUERY_FAILED);

    const double len = double(path_length(fx, w, fx.host.at(0, -5, 0), fx.host.at(0, 5, 0))) * fx.host.space.meters_per_unit;
    CHECK(len > 13.0);  // straight is 10 m; around the wall's end is about 14.1 m plus clearance
}

}  // namespace

int main()
{
    test::section("a volume cuts the navmesh", wall_cuts_the_mesh);
    return test::done();
}
