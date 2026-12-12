// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The path corridor (own code): widths cut by walls, and lane keeping.
#include "nav_test.hpp"
#include "src/nav_follow.hpp"

namespace {

void widths_and_lanes()
{
    for (int kind = 0; kind < 3; ++kind) {
        test::Host host{test::SpaceKind(kind)};
        const ages::nav::SpaceMap space = ages::nav::SpaceMap::from(host.space);
        const float k = 1.0f / host.space.meters_per_unit;
        const ages_nav_path_point path[2] = {{host.at(0, 0, 0), 0u, {}}, {host.at(10, 0, 0), 0u, {}}};
        const ages_nav_epic_edge walls[2] = {
            {host.at(-2, 1, 0), host.at(12, 1, 0), {}},   // 1 m to the right
            {host.at(-2, -2, 0), host.at(12, -2, 0), {}}, // 2 m to the left
        };
        ages_nav_corridor_slice slices[2] = {};
        CHECK(ages::nav::corridor_build(space, path, 2, walls, 2, 3.0f * k, slices, 2) == 2);
        CHECK(host.metres(slices[0].right, host.at(0, 1, 0)) < 0.01);
        CHECK(host.metres(slices[0].left, host.at(0, -2, 0)) < 0.01);

        const ages_vec3 target = host.at(3, 0, 0);
        const ages_vec3 kept = ages::nav::corridor_target(space, path, slices, 2, host.at(1, 0.5, 0), target);
        CHECK(host.metres(kept, host.at(3, 0.5, 0)) < 0.01);
        const ages_vec3 clamped = ages::nav::corridor_target(space, path, slices, 2, host.at(1, 5, 0), target);
        CHECK(host.metres(clamped, host.at(3, 1, 0)) < 0.01);
    }
}

void ported_queries()
{
    for (int kind = 0; kind < 3; ++kind) {
        test::Host host{test::SpaceKind(kind)};
        const ages::nav::SpaceMap space = ages::nav::SpaceMap::from(host.space);
        const float k = 1.0f / host.space.meters_per_unit;
        const ages_nav_path_point path[2] = {{host.at(0, 0, 0), 0u, {}}, {host.at(10, 0, 0), 0u, {}}};
        const ages_nav_corridor_slice slices[2] = {{host.at(0, -2, 0), host.at(0, 1, 0)},
                                                   {host.at(10, -2, 0), host.at(10, 1, 0)}};
        const ages_nav_epic_corridor c = {space.forward, space.right, host.space.meters_per_unit, 2, path, slices};
        const ages_vec3 position = host.at(3, 0.5, 0);

        ages_nav_epic_corridor_location here = {}, ahead = {};
        ages_nav_epic_corridor_nearest(&c, &position, &here);
        CHECK(here.portal == 0 && fabsf(here.t - 0.3f) < 1e-3f);
        ages_nav_epic_corridor_advance(&c, &here, 2.0f * k, &ahead);
        CHECK(host.metres(ahead.location, host.at(5, 0, 0)) < 0.01);

        ages_vec3 seen = {};
        ages_nav_epic_corridor_visible(&c, &here, &position, &ahead.location, 0.0f, &seen);
        CHECK(host.metres(seen, ahead.location) < 0.01);
        const ages_vec3 outside = host.at(5, 3, 0);
        ages_nav_epic_corridor_visible(&c, &here, &position, &outside, 20.0f * k, &seen);
        CHECK(host.metres(seen, slices[1].right) < 0.01);
    }
}

} // namespace

int main()
{
    test::section("ported corridor queries in three spaces", ported_queries);
    test::section("corridor widths and lanes in three spaces", widths_and_lanes);
    return test::done();
}
