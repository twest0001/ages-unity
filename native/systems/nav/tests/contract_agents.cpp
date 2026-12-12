// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The agent frame: arrival, avoidance, frame locking and job-order independence.
#include "nav_test.hpp"

namespace {

void arrives()
{
    for (int kind = 0; kind < 3; ++kind) {
        test::Fixture fx{test::SpaceKind(kind)};
        const ages_nav_world w = fx.world();
        fx.build_ground(w, 10.0);
        test::Crowd crowd(fx, w);
        const ages_nav_agent a = crowd.add(fx.host.at(-8, 0, 0));
        crowd.move(a, fx.host.at(8, 0, 0));
        bool arrived = false;
        for (int i = 0; i < 900; ++i) {
            crowd.step(1.0f / 60.0f);
            for (const ages_nav_event& e : crowd.events)
                arrived = arrived || (e.type == AGES_NAV_EVENT_ARRIVED && e.agent.id == a.id);
        }
        CHECK(arrived);
        CHECK(fx.host.metres(crowd.states[0].position, fx.host.at(8, 0, 0)) < 0.5);
    }
}

void passes_head_on()
{
    test::Fixture fx;
    const ages_nav_world w = fx.world();
    fx.build_ground(w, 10.0);
    test::Crowd crowd(fx, w);
    const ages_nav_agent a = crowd.add(fx.host.at(-6, 0, 0));
    const ages_nav_agent b = crowd.add(fx.host.at(6, 0.05, 0));
    crowd.move(a, fx.host.at(6, 0, 0));
    crowd.move(b, fx.host.at(-6, 0, 0));
    double closest = 1e9;
    for (int i = 0; i < 900; ++i) {
        crowd.step(1.0f / 60.0f);
        closest = std::min(closest, fx.host.metres(crowd.states[0].position, crowd.states[1].position));
    }
    CHECK(closest > 0.5); // force-based: a small overlap of the 0.7 m is allowed
}

void locked_during_frame()
{
    test::Fixture fx;
    const ages_nav_world w = fx.world();
    fx.build_ground(w, 5.0);
    test::Crowd crowd(fx, w);
    const ages_nav_agent a = crowd.add(fx.host.at(0, 0, 0));
    ages_nav_frame frame = {};
    frame.size = sizeof(frame);
    frame.version = AGES_NAV_STRUCT_VERSION;
    frame.dt = 0.1f;
    uint32_t jobs = 0;
    CHECK(fx.api->update_begin(fx.ctx, w, &frame, test::cview(crowd.states.data(), 1), &jobs) == AGES_OK);
    CHECK(fx.api->agent_remove(fx.ctx, w, a) == AGES_ERR_STATE);
    CHECK(fx.api->agents_stop(fx.ctx, w, test::cview(&a, 1)) == AGES_ERR_STATE);
    CHECK(fx.api->update_range(fx.ctx, w, 0, jobs, 0) == AGES_OK);
    ages_nav_agent_output out = {};
    std::vector<ages_nav_event> events(fx.info(w).max_events);
    ages_nav_frame_result r = {};
    r.size = sizeof(r);
    r.version = AGES_NAV_STRUCT_VERSION;
    CHECK(fx.api->update_end(fx.ctx, w, test::view(&out, 1), test::view(events.data(), events.size()), &r) == AGES_OK);
    CHECK(fx.api->agent_remove(fx.ctx, w, a) == AGES_OK);
    CHECK(fx.api->agent_remove(fx.ctx, w, a) == AGES_ERR_INVALID_HANDLE);
}

std::vector<ages_nav_agent_state> run_crowd(uint32_t grain, bool reverse)
{
    test::Fixture fx;
    const ages_nav_world w = fx.world();
    fx.build_ground(w, 10.0);
    test::Crowd crowd(fx, w);
    std::vector<ages_nav_agent> agents;
    for (int i = 0; i < 16; ++i) agents.push_back(crowd.add(fx.host.at(i < 8 ? -6 : 6, (i % 8) - 3.5, 0)));
    for (int i = 0; i < 16; ++i) crowd.move(agents[size_t(i)], fx.host.at(i < 8 ? 6 : -6, (i % 8) - 3.5, 0));
    for (int i = 0; i < 300; ++i) crowd.step(1.0f / 60.0f, grain, reverse);
    return crowd.states;
}

void job_order_does_not_matter()
{
    const auto a = run_crowd(1, false), b = run_crowd(5, true);
    CHECK(a.size() == b.size());
    CHECK(memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0);
}

} // namespace

int main()
{
    test::section("an agent arrives in three spaces", arrives);
    test::section("two agents pass head-on", passes_head_on);
    test::section("agents are locked during a frame", locked_during_frame);
    test::section("job size and order do not change results", job_order_does_not_matter);
    return test::done();
}
