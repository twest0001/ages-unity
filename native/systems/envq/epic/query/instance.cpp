// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Private/EnvironmentQuery/EnvQueryInstance.cpp (ExecuteOneStep, StoreTestResult, FinalizeGeneration,
//           Engine/Source/Runtime/AIModule/Private/EnvironmentQuery/EnvQueryInstance.cpp  FinalizeTest, FinalizeQuery, PickSingleItem, PickRandomItemOfScoreAtLeast)
//           Engine/Source/Runtime/AIModule/Classes/EnvironmentQuery/EnvQueryTest.h (CanRunAsFinalCondition)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Changes: the wall-clock time slice is an item budget, world queries are host
// request blocks, and no pointer or UObject state is kept.

#include "types.hpp"

namespace ages {
namespace envq {
namespace {

const OptionPlan& plan_of(const QueryInstance& q) { return q.tpl->options[q.s.option]; }

const uint32_t* order_of(const QueryInstance& q)
{
    const Array<uint32_t>& order = q.s.mode == AGES_ENVQ_RUN_SINGLE_BEST ? q.tpl->order_single : q.tpl->order_all;
    return order.data() + plan_of(q).order_first;
}

void pick_single(QueryInstance& q, uint32_t i)
{
    if (i >= q.items.size()) i = 0;
    const Item t = q.items[0];
    q.items[0] = q.items[i];
    q.items[i] = t;
    q.s.result_count = 1;
}

void finalize_query(QueryInstance& q)
{
    QueryState& s = q.s;
    if (s.valid_count == 0) {
        s.status = AGES_ENVQ_STATUS_FAILED;
        s.result_count = 0;
        return;
    }
    if (q.debug())
        for (uint32_t i = 0; i < q.items.size(); ++i) q.debug_scores[q.items[i].index] = q.items[i].score;
    const int32_t normalization = q.tpl->gens[plan_of(q).root].normalization;
    const bool normalized = normalization == AGES_ENVQ_NORMALIZE_NORMALIZED;
    if (s.mode == AGES_ENVQ_RUN_SINGLE_BEST) {
        if (!s.found_single) {
            if (!s.pass_on_single) {
                sort_scores(q);
                if (normalized) normalize_scores(q);
            }
            pick_single(q, 0);
        }
    } else if (s.mode == AGES_ENVQ_RUN_RANDOM_BEST_5PCT || s.mode == AGES_ENVQ_RUN_RANDOM_BEST_25PCT) {
        sort_scores(q);
        if (normalized) normalize_scores(q);
        const float pct = s.mode == AGES_ENVQ_RUN_RANDOM_BEST_5PCT ? 0.95f : 0.75f;
        const float min_score = q.items[0].score * pct;
        uint32_t best = s.valid_count;
        for (uint32_t i = 1; i < s.valid_count; ++i)
            if (q.items[i].score < min_score) {
                best = i;
                break;
            }
        pick_single(q, s.rng.next_below(best));
    } else {
        sort_scores(q);
        s.result_count = s.valid_count;
        if (normalization != AGES_ENVQ_NORMALIZE_UNALTERED) normalize_scores(q);
    }
    s.status = AGES_ENVQ_STATUS_SUCCESS;
}

// After a generator or test step: finish, or fall through to the next option.
void check_option_done(QueryInstance& q)
{
    QueryState& s = q.s;
    if (s.phase != kPhaseTest) return;
    if (s.valid_count > 0 && s.test_pos < plan_of(q).test_count) return;
    if (s.valid_count > 0 || s.option + 1 >= q.tpl->options.size()) {
        finalize_query(q);
        return;
    }
    ++s.option;
    s.phase = kPhaseGenerate;
    s.leaf = 0;
    s.gen_stage = kGenEmit;
}

void finalize_generation(QueryInstance& q)
{
    QueryState& s = q.s;
    const uint32_t n = q.items.size();
    for (uint32_t i = 0; i < n; ++i) {
        q.items[i].index = i;
        q.items[i].score = 0.0f;
        q.items[i].discarded = 0;
    }
    s.valid_count = n;
    s.found_single = 0;
    s.pass_on_single = 0;
    s.result_count = 0;
    s.phase = kPhaseTest;
    s.test_pos = 0;
    s.test_started = 0;
    q.values.resize(n);  // within the reservation
    if (q.debug()) {
        for (uint32_t i = 0; i < n; ++i) q.failed[i] = -1;
        for (uint32_t i = 0; i < n * s.test_cap * 2; ++i) q.debug_values[i] = 0.0f;
    }
}

void fail_item(QueryInstance& q, uint32_t i)
{
    q.items[i].discarded = 1;
    --q.s.valid_count;
    q.values[i] = -1.0f;
    if (q.debug()) q.failed[q.items[i].index] = int32_t(q.s.test_pos);
}

// FItemIterator::StoreTestResult.
void commit_item(QueryInstance& q, const ages_envq_test_desc& t, uint32_t i)
{
    QueryState& s = q.s;
    ItemAcc& a = s.acc;
    acc_check_passed(a, t);
    if (s.pass_on_single) {
        if (a.passed) {
            if (a.forced) q.values[i] = a.score;
            pick_single(q, i);
            s.found_single = 1;
        } else {
            fail_item(q, i);
        }
    } else {
        if (!a.passed && t.purpose != AGES_ENVQ_PURPOSE_SCORE) {
            fail_item(q, i);
        } else {
            if (t.context_score_op == AGES_ENVQ_CONTEXT_SCORE_AVERAGE && !a.forced)
                a.score = a.num_passed ? a.score / float(a.num_passed) : 0.0f;
            q.values[i] = a.score;
            if (q.debug()) q.debug_values[(q.items[i].index * s.test_cap + s.test_pos) * 2] = a.score;
        }
    }
    acc_reset(a);
}

// The first item at or after the cursor that is still in play.
uint32_t next_live(const QueryInstance& q, uint32_t i)
{
    while (i < q.items.size() && q.items[i].discarded) ++i;
    return i;
}

// Writes requests for the items from the cursor on, `per_item` per item. Does
// not move the cursor: an unanswered block is rebuilt identically.
template <class Make>
void write_block(QueryInstance& q, StepIo& io, uint32_t per_item, const Make& make)
{
    uint32_t i = q.s.cursor;
    uint32_t c = q.s.cursor_ctx;
    uint32_t n = 0;
    while (n < io.capacity) {
        if (c == 0) i = next_live(q, i);
        if (i >= q.items.size()) break;
        if (c == 0) {
            if (io.budget == 0) break;
            --io.budget;
        }
        ages_envq_host_request& r = io.requests[n++];
        __builtin_memset(&r, 0, sizeof(r));
        r.rot = dmath::quat_identity();
        make(i, c, &r);
        r.slot = io.slot;
        if (++c >= per_item) {
            ++i;
            c = 0;
        }
    }
    io.count = n;
    q.s.pending_count = n;
    q.s.pending_capacity = io.capacity;
    q.s.host_requests += n;
}

// Applies the answered block, in the order it was written.
template <class Apply, class Done>
void apply_block(QueryInstance& q, const StepIo& io, uint32_t per_item, const Apply& apply, const Done& done)
{
    uint32_t i = q.s.cursor;
    uint32_t c = q.s.cursor_ctx;
    for (uint32_t k = 0; k < q.s.pending_count && !q.s.found_single; ++k) {
        if (c == 0) i = next_live(q, i);
        if (i >= q.items.size()) break;
        apply(i, c, io.results[k]);
        if (++c >= per_item) {
            done(i);
            ++i;
            c = 0;
        }
    }
    q.s.cursor = i;
    q.s.cursor_ctx = c;
}

bool pass_complete(const QueryInstance& q)
{
    return q.s.found_single || (q.s.cursor_ctx == 0 && next_live(q, q.s.cursor) >= q.items.size());
}

void next_stage(QueryInstance& q, uint32_t stage)
{
    q.s.gen_stage = stage;
    q.s.cursor = q.s.gen_begin;
    q.s.cursor_ctx = 0;
}

// One request pass of the generator. Returns false while it still waits.
template <class Make, class Apply, class Done>
bool generator_pass(QueryInstance& q, StepIo& io, uint32_t per_item, bool apply_results, const Make& make,
                    const Apply& apply, const Done& done)
{
    if (apply_results) apply_block(q, io, per_item, apply, done);
    q.s.pending_count = 0;
    if (pass_complete(q)) return true;
    write_block(q, io, per_item, make);
    return false;
}

// Runs the current generator stage. Returns false when the step must yield.
bool step_generator(const World& w, QueryInstance& q, StepIo& io, bool answered)
{
    QueryState& s = q.s;
    const OptionPlan& plan = plan_of(q);
    if (s.leaf >= plan.leaf_count) {
        finalize_generation(q);
        check_option_done(q);
        return true;
    }
    const ages_envq_generator_desc& g = q.tpl->gens[q.tpl->leaves[plan.leaf_first + s.leaf]];
    switch (s.gen_stage) {
    case kGenEmit:
        if (s.leaf == 0) q.items.clear();
        s.gen_begin = q.items.size();
        generate_candidates(w, q, g);
        next_stage(q, kGenTrace);
        return true;
    case kGenTrace:
        if (needs_circle_trace(g)
            && !generator_pass(
                q, io, 1, answered,
                [&](uint32_t i, uint32_t, ages_envq_host_request* r) { circle_trace_request(w, q, g, q.items[i], r); },
                [&](uint32_t i, uint32_t, const ages_envq_host_result& res) { circle_trace_result(g, q.items[i], res); },
                [](uint32_t) {}))
            return false;
        next_stage(q, kGenProject);
        return true;
    case kGenProject:
        if (needs_projection(g)
            && !generator_pass(
                q, io, 1, answered,
                [&](uint32_t i, uint32_t, ages_envq_host_request* r) {
                    projection_request(w, g.projection, q.items[i].pos, r);
                },
                [&](uint32_t i, uint32_t, const ages_envq_host_result& res) {
                    if (!projection_result(w, g.projection, res, &q.items[i].pos)) q.items[i].discarded = 1;
                },
                [](uint32_t) {}))
            return false;
        next_stage(q, kGenPath);
        return true;
    case kGenPath: {
        const uint32_t centers = context_count(w, q, g.center);
        if (g.kind == AGES_ENVQ_GEN_PATHING_GRID && centers
            && !generator_pass(
                q, io, centers, answered,
                [&](uint32_t i, uint32_t c, ages_envq_host_request* r) {
                    pathing_grid_request(w, q, g, q.items[i], c, r);
                },
                // `center` marks an unreachable point until the item is done,
                // so that every item gets the same number of requests.
                [&](uint32_t i, uint32_t c, const ages_envq_host_result& res) {
                    if (c == 0) q.items[i].center = 0;
                    if (!res.hit) q.items[i].center = 1;
                },
                [&](uint32_t i) { q.items[i].discarded = q.items[i].center; }))
            return false;
        s.gen_stage = kGenCompact;
        return true;
    }
    default: {  // kGenCompact: drop the points that missed, keeping order
        uint32_t out = s.gen_begin;
        for (uint32_t i = s.gen_begin; i < q.items.size(); ++i)
            if (!q.items[i].discarded) q.items[out++] = q.items[i];
        q.items.resize(out);
        ++s.leaf;
        s.gen_stage = kGenEmit;
        return true;
    }
    }
}

void finish_test(QueryInstance& q, const ages_envq_test_desc& t)
{
    // FinalizeTest: the final condition of a single result search is not scored.
    if (!q.s.pass_on_single) normalize_item_scores(q, t);
    ++q.s.test_pos;
    q.s.test_started = 0;
    check_option_done(q);
}

bool step_test(const World& w, QueryInstance& q, StepIo& io, bool answered)
{
    QueryState& s = q.s;
    const OptionPlan& plan = plan_of(q);
    if (s.test_pos >= plan.test_count || s.valid_count == 0) {
        check_option_done(q);
        return true;
    }
    const uint32_t* order = order_of(q);
    const ages_envq_test_desc& t = q.tpl->tests[order[s.test_pos]];

    if (!s.test_started) {
        s.test_started = 1;
        s.cursor = 0;
        s.cursor_ctx = 0;
        s.pending_count = 0;
        acc_reset(s.acc);
        for (uint32_t i = 0; i < q.values.size(); ++i) q.values[i] = 0.0f;
        const bool final_condition = t.purpose != AGES_ENVQ_PURPOSE_SCORE
                                     && (t.purpose == AGES_ENVQ_PURPOSE_FILTER
                                         || t.score_equation == AGES_ENVQ_SCORE_CONSTANT);
        s.pass_on_single = s.test_pos + 1 >= plan.test_count && s.mode == AGES_ENVQ_RUN_SINGLE_BEST && final_condition;
        if (s.pass_on_single) {
            // Scored before: order the items so that the first pass is the best.
            for (uint32_t k = 0; k + 1 < plan.test_count; ++k)
                if (q.tpl->tests[order[k]].purpose != AGES_ENVQ_PURPOSE_FILTER) {
                    sort_scores(q);
                    break;
                }
        }
        test_begin(w, q, t);
        // 5.9: a test whose context has no value processes no item.
        if (!test_has_inputs(w, q, t)) {
            finish_test(q, t);
            return true;
        }
    }

    if (!test_needs_host(t)) {
        uint32_t i = next_live(q, s.cursor);
        while (i < q.items.size() && !s.found_single) {
            if (io.budget == 0) {
                s.cursor = i;
                return false;
            }
            --io.budget;
            acc_reset(s.acc);
            test_evaluate(w, q, t, i);
            commit_item(q, t, i);
            i = next_live(q, i + 1);
        }
        finish_test(q, t);
        return true;
    }

    const uint32_t per_item = test_requests_per_item(w, q, t);
    if (answered)
        apply_block(
            q, io, per_item,
            [&](uint32_t i, uint32_t c, const ages_envq_host_result& res) { test_result(w, q, t, i, c, res); },
            [&](uint32_t i) { commit_item(q, t, i); });
    s.pending_count = 0;
    if (pass_complete(q)) {
        finish_test(q, t);
        return true;
    }
    write_block(q, io, per_item, [&](uint32_t i, uint32_t c, ages_envq_host_request* r) {
        test_request(w, q, t, i, c, r);
    });
    return false;
}

}  // namespace

void query_step(const World& w, QueryInstance& q, StepIo& io)
{
    QueryState& s = q.s;
    // A block is answered only in the round that follows it, with the same layout.
    bool answered = s.pending_count > 0 && io.results != nullptr && s.pending_capacity == io.capacity;
    if (!answered) s.pending_count = 0;
    while (s.status == AGES_ENVQ_STATUS_PROCESSING) {
        const bool more = s.phase == kPhaseGenerate ? step_generator(w, q, io, answered) : step_test(w, q, io, answered);
        if (!more) break;
        // The answers belong to the first pass this step resumes.
        answered = false;
    }
}

}  // namespace envq
}  // namespace ages
