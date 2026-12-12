// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The moving-avoidance port: signs of each force and independence of the space.
#include "ages/epic/ages_nav_epic.h"
#include "nav_test.hpp"

namespace {

struct Result {
    double forward, right; // metres/s^2 in scene axes
};

double along(ages_vec3 v, ages_vec3 axis) { return double(v.x) * axis.x + double(v.y) * axis.y + double(v.z) * axis.z; }

struct Case {
    test::Host host;
    ages_nav_epic_space space = {};
    ages_nav_avoid_params params = {};
    ages_nav_epic_avoid_input in = {};
    ages_nav_epic_edge edge = {};
    ages_nav_epic_neighbour other = {};
    float k;

    explicit Case(test::SpaceKind kind) : host(kind), k(1.0f / host.space.meters_per_unit)
    {
        space = {host.space.up, host.space.forward, host.space.meters_per_unit, 0};
        ages_nav_epic_avoid_params_default(&params);
        ages_nav_epic_avoid_params_validate(&params);
        in.velocity = host.at(1.5, 0, 0);
        in.steer_accel = host.at(1, 0, 0);
        in.radius = 0.35f * k;
        in.max_speed = 3.5f * k;
        in.max_accel = 8.0f * k;
        in.dt = 1.0f / 60.0f;
        in.time_since_move_start = 10.0f;
        in.distance_to_goal = 20.0f * k;
        in.desired_speed = 1.5f * k;
        in.stop_at_goal = 1;
        in.edges_extruded = 1;
    }
    ages_nav_epic_avoid_output run() const
    {
        ages_nav_epic_avoid_output out = {};
        ages_nav_epic_avoid(&space, &params, &in, &out);
        return out;
    }
    Result scene(ages_vec3 v) const
    {
        return {along(v, host.space.forward) / k, along(v, host.space.right) / k};
    }
};

void alone()
{
    Case c(test::kYUpLeft);
    const Result r = c.scene(c.run().accel);
    CHECK(fabs(r.forward - 1.0) < 1e-4 && fabs(r.right) < 1e-4);
}

Result head_on(test::SpaceKind kind)
{
    Case c(kind);
    c.other.id = 2;
    c.other.position = c.host.at(2, 0.1, 0);
    c.other.velocity = c.host.at(-1.5, 0, 0);
    c.other.radius = 0.35f * c.k;
    c.other.can_avoid = 1;
    c.other.is_moving = 1;
    c.in.neighbours = &c.other;
    c.in.neighbour_count = 1;
    return c.scene(c.run().predictive_accel);
}

void turns_away_from_a_neighbour()
{
    const Result a = head_on(test::kZUpCm);
    CHECK(a.right < 0.0); // they pass slightly to our right, so we go left
    for (int kind = 1; kind < 3; ++kind) {
        const Result b = head_on(test::SpaceKind(kind));
        CHECK(fabs(a.forward - b.forward) < 1e-3 && fabs(a.right - b.right) < 1e-3);
    }
}

void keeps_off_a_wall()
{
    for (int kind = 0; kind < 3; ++kind) {
        Case c{test::SpaceKind(kind)};
        c.edge.start = c.host.at(-5, 0.2, 0);
        c.edge.end = c.host.at(5, 0.2, 0);
        const ages_vec3 r = c.host.space.right;
        c.edge.inward = {-r.x, -r.y, -r.z};
        c.in.edges = &c.edge;
        c.in.edge_count = 1;
        CHECK(c.scene(c.run().wall_accel).right < 0.0);
    }
}

} // namespace

int main()
{
    test::section("nobody around: steering passes through", alone);
    test::section("a head-on neighbour, in three spaces", turns_away_from_a_neighbour);
    test::section("a wall pushes inward", keeps_off_a_wall);
    return test::done();
}
