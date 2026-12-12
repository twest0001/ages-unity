// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The small rules: sort order, performance classes, layers, velocity, proxies,
// ops and the load budget.
#include <math.h>
#include <stdio.h>

#include "epic/cell_priority.hpp"
#include "epic/layer_state.hpp"
#include "epic/proxy_visibility.hpp"
#include "epic/stream_perf.hpp"
#include "epic/stream_policy.hpp"
#include "epic/stream_velocity.hpp"
#include "tests/test_support.hpp"

using namespace ages::stream;

namespace {

void sort_order()
{
    // Each key differs from `base` in one field and sorts before it.
    const CellSortKey base = {10, 1, 5, 0.5f, 7, 100};
    CellSortKey k = base;
    CHECK(!sort_before(base, k) && !sort_before(k, base));
    k = base, k.source_priority = 99;
    CHECK(sort_before(k, base) && !sort_before(base, k));
    k = base, k.level = 2;  // higher levels first
    CHECK(sort_before(k, base) && !sort_before(base, k));
    k = base, k.priority = 9;
    CHECK(sort_before(k, base));
    k = base, k.grid_priority = 4;
    CHECK(sort_before(k, base));
    k = base, k.spatial = 0.25f;
    CHECK(sort_before(k, base));
    k = base, k.cell = 6;
    CHECK(sort_before(k, base));
    // Earlier fields win over later ones.
    k = base, k.source_priority = 101, k.level = 9, k.priority = -100;
    CHECK(sort_before(base, k));

    const ExtentSortKey e = {10, 100, 5, 5, 7, 100};
    ExtentSortKey f = e;
    CHECK(!sort_before(e, f) && !sort_before(f, e));
    f = e, f.extent = 200;  // larger cells first
    CHECK(sort_before(f, e));
    f = e, f.sorting_distance = 1;
    CHECK(sort_before(f, e));
    const SourceWeight near_far[2] = {{100, 0.5f, 0}, {10000, 1.0f, 255}};
    CHECK(merge_sorting_distance(near_far, 1) <= merge_sorting_distance(near_far + 1, 1));
}

void performance()
{
    CHECK(perf_class(0.0f, 0.25f, 2.0f) == AGES_STREAM_PERF_IMMEDIATE);
    CHECK(perf_class(0.001f, 0.25f, 2.0f) == AGES_STREAM_PERF_CRITICAL);
    CHECK(perf_class(0.25f, 0.25f, 2.0f) == AGES_STREAM_PERF_SLOW);
    CHECK(perf_class(0.4999f, 0.25f, 2.0f) == AGES_STREAM_PERF_SLOW);
    CHECK(perf_class(0.5f, 0.25f, 2.0f) == AGES_STREAM_PERF_GOOD);

    CHECK(streaming_ratio(1000, 50, 250, true) == 0.0f);
    CHECK(fabsf(streaming_ratio(175, 50, 250, false) - 0.5f) < 1e-6f);

    const PerfThresholds t;
    bool block = true;
    CHECK(cell_performance(t, 1.0f, false, kNoValue, &block) == AGES_STREAM_PERF_GOOD && !block);
    CHECK(cell_performance(t, 0.1f, false, kNoValue, &block) == AGES_STREAM_PERF_CRITICAL && !block);
    CHECK(cell_performance(t, 0.1f, true, 0.1f, &block) == AGES_STREAM_PERF_CRITICAL && block);
    CHECK(cell_performance(t, 0.9f, true, 0.9f, &block) == AGES_STREAM_PERF_GOOD && !block);
    // A worse non-blocking source does not turn a comfortable blocking one into a block.
    CHECK(cell_performance(t, 0.1f, true, 0.9f, &block) == AGES_STREAM_PERF_CRITICAL && !block);
}

void layers()
{
    // Layer 0 is the parent of layer 1; layer 2 stands alone.
    const uint32_t order[3] = {0, 1, 2};
    const uint32_t parents[3] = {AGES_STREAM_NONE, 0, AGES_STREAM_NONE};
    const uint32_t both[2] = {1, 2};
    uint32_t cases = 0;
    for (int8_t p = 0; p <= 2; ++p)
        for (int8_t c = 0; c <= 2; ++c)
            for (int8_t o = 0; o <= 2; ++o) {
                const int8_t requested[3] = {p, c, o};
                int8_t effective[3];
                resolve_effective_layers(order, parents, requested, 3, effective);
                const int8_t child = c < p ? c : p;
                CHECK(effective[0] == p && effective[1] == child && effective[2] == o);
                CHECK(resolve_cell_layer_state(effective, both, 2, false) == (child > o ? child : o));
                CHECK(resolve_cell_layer_state(effective, both, 2, true) == (child < o ? child : o));
                ++cases;
            }
    CHECK(cases == 27);
    CHECK(resolve_cell_layer_state(nullptr, nullptr, 0, true) == AGES_STREAM_ACTIVATED);
}

void velocity()
{
    VelocityState s = {};
    ages_vec3 v = average_velocity(&s, {100, 0, 0}, 10.0, 50, 5);  // new source
    CHECK(v.x == 0 && s.seen == 1);
    for (int i = 1; i <= 10; ++i) v = average_velocity(&s, {100.0f + i, 0, 0}, 10.0 + 0.02 * i, 50, 5);
    CHECK(fabsf(v.x - 50.0f) < 0.1f);
    v = average_velocity(&s, {111, 0, 0}, 10.2, 50, 5);  // same time again
    CHECK(v.x == 0);
    v = average_velocity(&s, {500, 0, 0}, 10.22, 50, 5);  // teleport
    CHECK(v.x == 0);
    v = average_velocity(&s, {501, 0, 0}, 10.24, 50, 5);
    CHECK(v.x > 40);
    v = average_velocity(&s, {502, 0, 0}, 20.0, 50, 5);  // a gap
    CHECK(v.x == 0);
    VelocityState fresh = {};  // a new id starts from nothing
    CHECK(average_velocity(&fresh, {7, 7, 7}, 20.0, 50, 5).x == 0);
}

void proxies()
{
    CHECK(proxy_visible(true, false) && !proxy_visible(true, true) && !proxy_visible(false, false));
    CHECK(should_warmup(false, 5) && !should_warmup(true, 5) && !should_warmup(false, 0));
    WarmupState w;
    for (uint32_t f = 10; f < 14; ++f) {
        CHECK(prepare_to_warmup(&w, f, 5));
        CHECK(prepare_to_warmup(&w, f, 5));  // asking twice in a frame counts once
    }
    CHECK(prepare_to_warmup(&w, 14, 5));
    CHECK(!prepare_to_warmup(&w, 15, 5));
    CHECK(prepare_to_warmup(&w, 17, 5));  // skipped a frame: starts over
}

void ops()
{
    CHECK(policy_op(0, 0) == AGES_STREAM_OP_NONE && policy_op(2, 2) == AGES_STREAM_OP_NONE);
    CHECK(policy_op(0, 1) == AGES_STREAM_OP_LOAD && policy_op(0, 2) == AGES_STREAM_OP_LOAD);
    CHECK(policy_op(1, 2) == AGES_STREAM_OP_ACTIVATE && policy_op(2, 1) == AGES_STREAM_OP_DEACTIVATE);
    CHECK(policy_op(2, 0) == AGES_STREAM_OP_UNLOAD && policy_op(1, 0) == AGES_STREAM_OP_UNLOAD);
    CHECK(merge_target(1, 2) == 2);
    CHECK(skip_for_performance(true, AGES_STREAM_OP_ACTIVATE, false));
    CHECK(!skip_for_performance(true, AGES_STREAM_OP_ACTIVATE, true));
    CHECK(!skip_for_performance(false, AGES_STREAM_OP_ACTIVATE, false));
    CHECK(!skip_for_performance(true, AGES_STREAM_OP_UNLOAD, false));
    LoadBudget budget(4, 2, false);
    CHECK(budget.take(false) && budget.take(false) && !budget.take(false) && budget.take(true));
    LoadBudget blocking(4, 4, true);
    CHECK(blocking.take(false));
}

}  // namespace

int main()
{
    sort_order();
    printf("AGES-PASS ws-a.2-sort every sort field, in order\n");
    performance();
    printf("AGES-PASS ws-a.2-perf classes at ratio 0, 0.25 and 0.5\n");
    layers();
    printf("AGES-PASS ws-a.2-layers ANY/ALL x parent caps, 27 states\n");
    velocity();
    printf("AGES-PASS ws-a.2-velocity reset on new id, teleport and gap\n");
    proxies();
    ops();
    printf("AGES-PASS ws-a.2-policy warmup, ops and load budget\n");
    return 0;
}
