// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Path following (own code) and the steering port it feeds.
#include "ages/epic/ages_nav_epic.h"
#include "nav_test.hpp"
#include "src/nav_follow.hpp"

namespace {

using ages::nav::FollowInput;
using ages::nav::FollowOutput;
using ages::nav::FollowState;
using ages::nav::SpaceMap;

struct Rig {
    test::Host host;
    SpaceMap space;
    ages_nav_agent_params params = {};
    std::vector<ages_nav_path_point> path;
    FollowState state = {};
    float k;

    Rig(test::SpaceKind kind, std::initializer_list<std::pair<double, double>> points)
        : host(kind), space(SpaceMap::from(host.space)), k(1.0f / host.space.meters_per_unit)
    {
        params.block_check_interval_s = 0.5f;
        params.block_min_move_m = 0.1f;
        params.block_sample_count = 8;
        for (const auto& p : points) path.push_back({host.at(p.first, p.second, 0), 0u, {}});
        ages::nav::follow_start(&state, uint32_t(path.size()));
    }
    FollowOutput update(double forward, double right, float dt = 0.1f)
    {
        FollowInput in = {};
        in.position = host.at(forward, right, 0);
        in.path = path.data();
        in.params = &params;
        in.radius = 0.35f * k;
        in.acceptance_radius = 0.1f * k;
        in.look_ahead = 2.0f * k;
        in.dt = dt;
        FollowOutput out = {};
        ages::nav::follow_update(space, &state, in, &out);
        return out;
    }
};

void straight_line()
{
    for (int kind = 0; kind < 3; ++kind) {
        Rig r{test::SpaceKind(kind), {{0, 0}, {10, 0}}};
        FollowOutput o = r.update(0, 0);
        CHECK(r.state.status == AGES_NAV_STATUS_MOVING);
        CHECK(r.host.metres(o.target, r.host.at(2, 0, 0)) < 0.01);
        CHECK(fabs(o.distance_to_goal / r.k - 10.0f) < 0.01f);
        CHECK(r.update(5, 5).replan == 1);
        o = r.update(9.8, 0);
        CHECK(o.event == AGES_NAV_EVENT_ARRIVED && r.state.result == AGES_NAV_RESULT_SUCCESS);
    }
}

void overshot_corner()
{
    Rig r{test::kYUpLeft, {{0, 0}, {5, 0}, {5, 5}}};
    r.update(0, 0);
    CHECK(r.state.segment == 0);
    r.update(5.6, 0.5);
    CHECK(r.state.segment == 1);
}

void smart_link()
{
    for (int success = 0; success < 2; ++success) {
        Rig r{test::kZUpCm, {{0, 0}, {3, 0}, {6, 0}, {9, 0}}};
        r.path[1].flags = AGES_NAV_POINT_LINK_ENTRY;
        r.path[1].link.id = 7;
        r.path[2].flags = AGES_NAV_POINT_LINK_EXIT;
        r.update(0, 0);
        const FollowOutput o = r.update(3.01, 0);
        CHECK(o.event == AGES_NAV_EVENT_LINK_REACHED && o.link.id == 7);
        CHECK(r.state.status == AGES_NAV_STATUS_PAUSED);
        ages::nav::follow_finish_link(&r.state, uint32_t(success));
        CHECK(r.state.status == (success ? AGES_NAV_STATUS_MOVING : AGES_NAV_STATUS_IDLE));
        if (!success) CHECK(r.state.result == AGES_NAV_RESULT_ABORTED);
    }
}

void blocked()
{
    Rig r{test::kYUpRight, {{0, 0}, {10, 0}}};
    int events = 0, replans = 0;
    for (int i = 0; i < 60; ++i) {
        const FollowOutput o = r.update(1, 0, 0.5f);
        events += o.event == AGES_NAV_EVENT_BLOCKED;
        replans += o.replan != 0;
    }
    // Stuck: new paths are asked for first, then the move ends BLOCKED.
    CHECK(replans >= 3 && events == 1 && r.state.result == AGES_NAV_RESULT_BLOCKED);
}

void one_point_is_no_path()
{
    Rig r{test::kYUpLeft, {{0, 0}}};
    CHECK(r.state.status == AGES_NAV_STATUS_IDLE && r.state.result == AGES_NAV_RESULT_INVALID);
}

void steering()
{
    test::Host host(test::kYUpLeft);
    const ages_nav_epic_space space = {host.space.up, host.space.forward, 1.0f, 0};
    ages_nav_epic_steer_input in = {};
    in.target = host.at(2, 0, 0);
    in.target_forward = host.space.forward;
    in.distance_to_goal = 10.0f;
    in.max_speed = 3.5f;
    in.max_accel = 8.0f;
    in.radius = 0.35f;
    in.reaction_s = 0.3f;
    in.look_ahead_s = 1.0f;
    in.stop_at_goal = 1;
    ages_nav_epic_steer_output out = {};
    ages_nav_epic_steer(&space, &in, &out);
    CHECK(out.accel.z > 0.0f && fabsf(out.accel.x) < 1e-4f && out.halt == 0);

    in.standing = 1;
    in.target = host.at(0.05, 0, 0);
    ages_nav_epic_steer(&space, &in, &out);
    CHECK(out.halt == 1);
}

} // namespace

int main()
{
    test::section("straight path: look ahead, replan, arrive", straight_line);
    test::section("an overshot corner is passed", overshot_corner);
    test::section("smart link pauses, then continues or aborts", smart_link);
    test::section("standing still becomes blocked", blocked);
    test::section("one point is no path", one_point_is_no_path);
    test::section("steering starts and halts", steering);
    return test::done();
}
