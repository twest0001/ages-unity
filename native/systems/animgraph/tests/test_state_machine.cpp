// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Rules, blend timing, interruption (default and explicit), order of transitions and
// blends, first-update snap, save/load into a fresh context.
#include "graph_test.hpp"

using namespace graph_test;

namespace {

// walk and run clips -> a two-state machine on "speed" -> output.
struct Locomotion {
    ages_ag_node nodes[4];
    const int32_t inputs[1] = {2};
    ages_ag_param param = {ages_name_id("speed"), AGES_AG_PARAM_FLOAT, 0.0f};
    ages_ag_machine machine = {ages_name_id("loco"), 0, 2, 0, 0, 0};
    ages_ag_state states[2] = {{ages_name_id("walk"), 0, 0, 1, 0}, {ages_name_id("run"), 1, 1, 1, 0}};
    ages_ag_transition transitions[2] = {};
    ages_ag_condition conditions[2] = {};
    ages_anim_graph_desc desc = {};

    Locomotion()
    {
        nodes[0] = node(AGES_AG_NODE_CLIP);
        nodes[0].asset = kWalk;
        nodes[0].flags = AGES_AG_FLAG_LOOP;
        nodes[1] = node(AGES_AG_NODE_CLIP);
        nodes[1].asset = kRun;
        nodes[1].flags = AGES_AG_FLAG_LOOP;
        nodes[2] = node(AGES_AG_NODE_STATE_MACHINE);
        nodes[3] = node(AGES_AG_NODE_OUTPUT, 0, 1);
        for (uint32_t i = 0; i < 2; ++i) {
            transitions[i].to_state = 1 - i;
            transitions[i].first_condition = i;
            transitions[i].condition_count = 1;
            transitions[i].duration = 0.2f;
            conditions[i].kind = AGES_AG_COND_PARAM;
            conditions[i].op = i == 0 ? AGES_AG_OP_GT : AGES_AG_OP_LT;
            conditions[i].value = 0.5f;
        }
        desc.size = sizeof desc;
        desc.version = AGES_ANIM_GRAPH_DESC_VERSION;
        desc.param_count = 1;
        desc.node_count = 4;
        desc.input_count = 1;
        desc.machine_count = 1;
        desc.state_count = 2;
        desc.transition_count = 2;
        desc.condition_count = 2;
        desc.params = &param;
        desc.nodes = nodes;
        desc.inputs = inputs;
        desc.machines = &machine;
        desc.states = states;
        desc.transitions = transitions;
        desc.conditions = conditions;
    }
};

constexpr float kStep = 1.0f / 30.0f;

void test_transitions()
{
    World w;
    Locomotion graph;
    Blob blob;
    Player p(w, graph.desc, blob);
    p.run(kStep);
    CHECK(p.machine().state == 0);

    // Transitions are looked for before the blends advance: the new blend gets this frame's time.
    p.set("speed", 1.0f);
    p.run(kStep);
    CHECK(p.machine().state == 1 && p.machine().previous_state == 0);
    CHECK_NEAR(p.machine().transition_alpha, kStep / 0.2f, 1e-4f);

    // A new transition out of the destination state may start while the blend runs.
    p.set("speed", 0.0f);
    p.run(kStep);
    CHECK(p.machine().state == 0 && p.machine().previous_state == 1);
    CHECK_NEAR(p.machine().transition_alpha, kStep / 0.2f, 1e-4f);
    for (int i = 0; i < 8; ++i) p.run(kStep);
    CHECK_NEAR(p.machine().transition_alpha, 1.0f, 1e-5f);
}

void test_non_interruptible()
{
    World w;
    Locomotion graph;
    graph.transitions[0].flags = AGES_AG_TRANSITION_NON_INTERRUPTIBLE;
    Blob blob;
    Player p(w, graph.desc, blob);
    p.run(kStep);
    p.set("speed", 1.0f);
    p.run(kStep);
    CHECK(p.machine().state == 1);

    // The way back waits for the blend to end.
    p.set("speed", 0.0f);
    p.run(kStep);
    CHECK(p.machine().state == 1);
    CHECK_NEAR(p.machine().transition_alpha, 2.0f * kStep / 0.2f, 1e-4f);
    for (int i = 0; i < 8; ++i) p.run(kStep);
    CHECK(p.machine().state == 0);
}

// The earlier behaviour, as options: blends advance first, and only an INTERRUPTIBLE blend is interrupted.
void test_explicit_options()
{
    {
        World w;
        Locomotion graph;
        graph.machine.flags = AGES_AG_MACHINE_ADVANCE_FIRST | AGES_AG_MACHINE_EXPLICIT_INTERRUPT;
        Blob blob;
        Player p(w, graph.desc, blob);
        p.run(kStep);
        p.set("speed", 1.0f);
        p.run(kStep);
        CHECK(p.machine().state == 1 && p.machine().previous_state == 0);
        CHECK_NEAR(p.machine().transition_alpha, 0.0f, 1e-5f);  // a new blend starts at zero

        // Not flagged: the way back waits for the blend to end.
        p.set("speed", 0.0f);
        p.run(kStep);
        CHECK(p.machine().state == 1);
        CHECK_NEAR(p.machine().transition_alpha, kStep / 0.2f, 1e-4f);
        for (int i = 0; i < 8; ++i) p.run(kStep);
        CHECK(p.machine().state == 0);
    }
    {
        World w;
        Locomotion graph;
        graph.machine.flags = AGES_AG_MACHINE_EXPLICIT_INTERRUPT;
        graph.transitions[0].flags = AGES_AG_TRANSITION_INTERRUPTIBLE;
        Blob blob;
        Player p(w, graph.desc, blob);
        p.run(kStep);
        p.set("speed", 1.0f);
        p.run(kStep);
        p.set("speed", 0.0f);
        p.run(kStep);
        CHECK(p.machine().state == 0 && p.machine().previous_state == 1);
    }
}

// A transition taken on the first update switches at once unless the machine asks to blend it.
void test_first_update()
{
    {
        World w;
        Locomotion graph;
        Blob blob;
        Player p(w, graph.desc, blob);
        p.set("speed", 1.0f);
        p.run(kStep);
        CHECK(p.machine().state == 1 && p.machine().previous_state == 1);
        CHECK_NEAR(p.machine().transition_alpha, 1.0f, 1e-5f);
    }
    {
        World w;
        Locomotion graph;
        graph.machine.flags = AGES_AG_MACHINE_BLEND_ON_FIRST;
        Blob blob;
        Player p(w, graph.desc, blob);
        p.set("speed", 1.0f);
        p.run(kStep);
        CHECK(p.machine().state == 1 && p.machine().previous_state == 0);
        CHECK_NEAR(p.machine().transition_alpha, kStep / 0.2f, 1e-4f);
    }
}

void test_state_into_fresh_context()
{
    Locomotion graph;
    World a, b;
    Blob blob_a, blob_b, saved, again;
    Player pa(a, graph.desc, blob_a);
    Player pb(b, graph.desc, blob_b);
    pa.run(kStep);
    pa.set("speed", 1.0f);
    for (int i = 0; i < 4; ++i) pa.run(kStep);  // mid-blend

    const ages_writer first = saved.writer();
    CHECK(a.desc->state_save(a.ctx, &first) == AGES_OK);
    CHECK(b.desc->state_load(b.ctx, saved.data, saved.size) == AGES_OK);
    const ages_writer second = again.writer();
    CHECK(b.desc->state_save(b.ctx, &second) == AGES_OK);
    CHECK(saved.size == again.size && memcmp(saved.data, again.data, saved.size) == 0);

    pb.instance = pa.instance;  // handles survive
    pa.run(kStep);
    pb.run(kStep);
    CHECK(memcmp(pa.poses, pb.poses, sizeof pa.poses) == 0);
}

}  // namespace

int main()
{
    test_transitions();
    test_non_interruptible();
    test_explicit_options();
    test_first_update();
    test_state_into_fresh_context();
    printf("ok\n");
    return 0;
}
