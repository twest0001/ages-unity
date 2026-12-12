// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A crowd must walk around a wall through its open end, not slide along it toward the goal.
#include "nav_test.hpp"

namespace {

void walk_around_wall()
{
    test::Fixture fx;
    const ages_nav_world w = fx.world();
    // A wall 0.6 m thick along the forward axis from -10 to +4 m; the ground ends at +-10 m.
    ages_nav_area_volume wall = {};
    wall.center = fx.host.at(-3, 0, 1);
    wall.half_extents = {0.3f, 2.0f, 7.0f};  // right, up, forward
    wall.rot = {0, 0, 0, 1};
    wall.area = AGES_NAV_AREA_NONE;
    CHECK(fx.build_ground(w, 10.0, &wall, 1).tiles_built > 0);

    test::Crowd crowd(fx, w);
    std::vector<ages_nav_agent> agents;
    const int n = 12;
    for (int i = 0; i < n; ++i) agents.push_back(crowd.add(fx.host.at(-4 + (i % 4) * 1.2, -7 + (i / 4) * 1.0, 0)));
    for (int i = 0; i < n; ++i) crowd.move(agents[size_t(i)], fx.host.at(-4 + (i % 4) * 1.2, 7 + (i / 4) * 1.0, 0));

    for (int frame = 0; frame < 60 * 40; ++frame) crowd.step(1.0f / 60.0f);
    // Crowded goals leave some agents idle a little short of their spot; all must be across the wall.
    int across = 0;
    for (int i = 0; i < n; ++i) {
        const ages_vec3 goal = fx.host.at(-4 + (i % 4) * 1.2, 7 + (i / 4) * 1.0, 0);
        if (fx.host.metres(crowd.states[size_t(i)].position, goal) < 2.5) ++across;
    }
    printf("crowd across the wall: %d of %d\n", across, n);
    CHECK(across == n);
}

// The demo yard: a wall across the middle with two 3 m gaps (one shut), two teams of 18 crossing in opposite directions.
void two_way_through_gaps()
{
    test::Fixture fx;
    const ages_nav_world w = fx.world();
    ages_nav_area_volume walls[10] = {};
    const double centre[3] = {-10.25, 0.0, 10.25}, length[3] = {5.5, 9.0, 5.5};  // along forward
    for (int i = 0; i < 3; ++i) {
        walls[i].center = fx.host.at(centre[i], 0, 1);
        walls[i].half_extents = {0.3f, 1.5f, float(length[i] * 0.5)};
        walls[i].rot = {0, 0, 0, 1};
        walls[i].area = AGES_NAV_AREA_NONE;
    }
    // Pillars 1.6 m square, as in the demo (forward, right).
    const double pillars[6][2] = {{1, -8}, {-9, -8}, {7, -12}, {-1, 8}, {9, 8}, {-7, 12}};
    for (int i = 0; i < 6; ++i) {
        walls[3 + i].center = fx.host.at(pillars[i][0], pillars[i][1], 1);
        walls[3 + i].half_extents = {0.8f, 1.0f, 0.8f};
        walls[3 + i].rot = {0, 0, 0, 1};
        walls[3 + i].area = AGES_NAV_AREA_NONE;
    }
    // The door: the gap at +6 m is shut, so everybody uses the other one.
    walls[9].center = fx.host.at(6, 0, 1);
    walls[9].half_extents = {0.3f, 1.5f, 1.5f};
    walls[9].rot = {0, 0, 0, 1};
    walls[9].area = AGES_NAV_AREA_NONE;
    CHECK(fx.build_ground(w, 13.0, walls, 10).tiles_built > 0);

    test::Crowd crowd(fx, w);
    const int n = 36;
    std::vector<ages_nav_agent> agents;
    std::vector<ages_vec3> goals;
    for (int i = 0; i < n; ++i) {
        const int team = i % 2, k = i / 2;
        const double f = -11.0 + (k % 6) * 4.4, r = (team ? 1 : -1) * (6.0 + (k / 6) * 1.6);
        agents.push_back(crowd.add(fx.host.at(f, r, 0)));
        goals.push_back(fx.host.at(f * 0.9, -r, 0));
        crowd.move(agents.back(), goals.back());
    }
    std::vector<ages_vec3> last(size_t(n), ages_vec3{});
    std::vector<double> stalled(size_t(n), 0.0), travelled(size_t(n), 0.0);
    double worst_stall = 0.0;
    std::vector<double> best(size_t(n), 1e30), best_t(size_t(n), 0.0);
    int stuck_flags = 0;
    std::vector<char> flagged(size_t(n), 0);
    int arrived_at = -1;
    for (int frame = 0; frame < 30 * 60; ++frame) {
        crowd.step(1.0f / 30.0f);
        int done = 0;
        for (int i = 0; i < n; ++i) {
            const ages_vec3 p = crowd.states[size_t(i)].position;
            const double moved = fx.host.metres(p, last[size_t(i)]);
            if (frame) travelled[size_t(i)] += moved;
            last[size_t(i)] = p;
            int32_t status = 0;
            double rem = 0.0;
            for (const ages_nav_agent_output& o : crowd.outputs)
                if (o.agent.id == agents[size_t(i)].id) { status = o.status; rem = o.distance_to_goal; }
            const double now = frame / 30.0;
            if (status == AGES_NAV_STATUS_IDLE) { best[size_t(i)] = 1e30; best_t[size_t(i)] = now; }
            else if (best[size_t(i)] > 1e29 || rem <= best[size_t(i)] - 0.3 / double(fx.host.space.meters_per_unit)) { best[size_t(i)] = rem; best_t[size_t(i)] = now; }
            else if (now - best_t[size_t(i)] > 1.5) { best_t[size_t(i)] = now; ++stuck_flags; flagged[size_t(i)] = 1; }
            const bool moving = status == AGES_NAV_STATUS_MOVING;
            stalled[size_t(i)] = moving && moved < 0.05 / 30.0 ? stalled[size_t(i)] + 1.0 / 30.0 : 0.0;
            if (stalled[size_t(i)] > worst_stall) worst_stall = stalled[size_t(i)];
            if (status == AGES_NAV_STATUS_IDLE) ++done;
        }
        if (done == n && arrived_at < 0) arrived_at = frame;
    }
    int near_goal = 0;
    for (int i = 0; i < n; ++i)
        if (fx.host.metres(crowd.states[size_t(i)].position, goals[size_t(i)]) < 1.5) ++near_goal;
    printf("two-way: all idle at frame %d, %d of %d within 1.5 m of the goal, longest stall %.1f s\n", arrived_at, near_goal, n, worst_stall);
    int agents_flagged = 0;
    for (char f : flagged) agents_flagged += f;
    printf("two-way: %d stuck flags on %d agents\n", stuck_flags, agents_flagged);
    CHECK(near_goal == n);
    CHECK(worst_stall < 2.0);
}

}  // namespace

int main()
{
    test::section("a crowd walks around a wall", walk_around_wall);
    test::section("two teams cross through gaps", two_way_through_gaps);
    return test::done();
}
