// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Classes/EnvironmentQuery/EnvQueryTypes.h (FEnvQueryInstance, FEnvQueryItem, FItemIterator)
//           Engine/Source/Runtime/AIModule/Private/EnvironmentQuery/EnvQueryTypes.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "src/templates.hpp"
#include "src/world.hpp"

namespace ages {
namespace envq {

constexpr float kSkippedValue = -3.402823466e+38f;  // UEnvQueryTypes::SkippedItemValue
constexpr float kBigNumber = 3.4e+38f;

// One generated item (every 5.9 item type collapses into this record).
struct Item {
    ages_vec3 pos;
    float score;
    ages_quat rot;
    uint64_t entity;
    uint32_t index;  // generation order (5.9 DataOffset)
    uint32_t center; // generator context value that produced it
    int32_t type;    // AGES_ENVQ_ITEM_*
    uint32_t discarded;
};
static_assert(sizeof(Item) == 56, "no padding: items are saved as bytes");

// The iterator's per-item accumulator (FItemIterator). Kept in the instance
// because an item's context values may span two request blocks.
struct ItemAcc {
    float score;
    uint32_t num_passed;
    uint32_t num_tests;
    uint32_t passed;
    uint32_t forced;
};

enum : uint32_t { kPhaseGenerate = 0, kPhaseTest = 1 };
enum : uint32_t { kGenEmit = 0, kGenTrace, kGenProject, kGenPath, kGenCompact };

// Everything scalar about a running query. Plain data: saved as bytes.
struct QueryState {
    uint64_t handle, template_id, template_hash, querier, listener, user, seed;
    ages_vec3 querier_pos;
    ages_quat querier_rot;
    int32_t mode;
    uint32_t run_flags;
    int32_t status;
    uint32_t reported;
    uint32_t option;
    uint32_t phase;
    uint32_t leaf;       // current generator of the option
    uint32_t gen_stage;  // kGen*
    uint32_t gen_begin;  // first item of the current generator
    uint32_t test_pos;   // position in the option's run order
    uint32_t test_started;
    float test_param;    // value computed once per test (batch path range)
    uint32_t cursor;     // CurrentTestStartingItem, also the generator pass cursor
    uint32_t cursor_ctx; // next context value of that item
    ItemAcc acc;
    uint32_t valid_count;
    uint32_t pass_on_single;  // bPassOnSingleResult
    uint32_t found_single;    // bFoundSingleResult
    uint32_t result_count;
    uint32_t item_cap;
    uint32_t test_cap;
    uint32_t frames;
    uint32_t host_requests;
    uint32_t info_flags;  // AGES_ENVQ_QINFO_*
    uint32_t pending_count;
    uint32_t pending_capacity;
    uint32_t querier_live;  // the querier was a registered entity at query_run
    Rng rng;
    uint64_t budget_used;  // item evaluations this frame
};

struct QueryInstance {
    QueryState s;
    const Template* tpl = nullptr;
    Array<Item> items;
    Array<float> values;        // current test's raw value per item position
    Array<float> debug_values;  // [item.index][test_pos] {raw, weighted}
    Array<int32_t> failed;      // [item.index] failing test position, -1
    Array<float> debug_scores;  // [item.index] total before final normalization
    Array<ages_envq_param> params;
    Array<ages_envq_context_value> contexts;  // sorted by context, authored order within one
    Array<uint64_t> ids;                      // scratch for the perceived generator

    explicit QueryInstance(Host h)
        : items(h), values(h), debug_values(h), failed(h), debug_scores(h), params(h), contexts(h), ids(h)
    {
        __builtin_memset(static_cast<void*>(&s), 0, sizeof(s));
    }
    bool debug() const { return (s.run_flags & AGES_ENVQ_RUN_DEBUG) != 0; }
};

// The host side of one step of one slot.
struct StepIo {
    ages_envq_host_request* requests;  // this slot's slice
    const ages_envq_host_result* results;  // previous round's slice, null in round 0
    uint32_t capacity;
    uint32_t count;
    uint32_t slot;
    uint64_t budget;  // item evaluations left this frame
};

struct ContextValue {
    ages_vec3 pos;
    ages_quat rot;
    uint64_t entity;
};

float value_of(const QueryInstance& q, const ages_envq_value& v);
inline bool bool_of(const QueryInstance& q, const ages_envq_value& v) { return value_of(q, v) > 0.0f; }
int32_t int_of(const QueryInstance& q, const ages_envq_value& v);
uint32_t context_count(const World& w, const QueryInstance& q, uint32_t context);
// `item` is read for CTX_ITEM only.
ContextValue context_value(const World& w, const QueryInstance& q, uint32_t context, uint32_t k, const Item* item);

// Test order (template_sort.cpp).
bool test_works_on_floats(const ages_envq_test_desc& t);
int32_t test_default_cost(int32_t kind);
void sort_tests(const ages_envq_test_desc* tests, uint32_t first, uint32_t count, bool auto_sort, bool single_result,
                uint32_t* out);

// Iterator (normalize.cpp).
void acc_reset(ItemAcc& a);
void acc_set_float(ItemAcc& a, const ages_envq_test_desc& t, float score, float min, float max);
void acc_set_bool(ItemAcc& a, const ages_envq_test_desc& t, bool score, bool expected);
void acc_force(ItemAcc& a, bool passed, float score);
void acc_check_passed(ItemAcc& a, const ages_envq_test_desc& t);
void normalize_item_scores(QueryInstance& q, const ages_envq_test_desc& t);
void normalize_scores(QueryInstance& q);
void sort_scores(QueryInstance& q);

// Generators (generators.cpp).
uint64_t generator_bound(const World& w, const QueryInstance& q, const ages_envq_generator_desc& g);
void generate_candidates(const World& w, QueryInstance& q, const ages_envq_generator_desc& g);
bool needs_circle_trace(const ages_envq_generator_desc& g);
bool needs_projection(const ages_envq_generator_desc& g);
void circle_trace_request(const World& w, const QueryInstance& q, const ages_envq_generator_desc& g, const Item& item,
                          ages_envq_host_request* r);
void circle_trace_result(const ages_envq_generator_desc& g, Item& item, const ages_envq_host_result& res);
void projection_request(const World& w, const ages_envq_trace& t, ages_vec3 point, ages_envq_host_request* r);
bool projection_result(const World& w, const ages_envq_trace& t, const ages_envq_host_result& res, ages_vec3* out);
void pathing_grid_request(const World& w, const QueryInstance& q, const ages_envq_generator_desc& g, const Item& item,
                          uint32_t center, ages_envq_host_request* r);

// Tests (tests.cpp).
bool test_needs_host(const ages_envq_test_desc& t);
bool test_has_inputs(const World& w, const QueryInstance& q, const ages_envq_test_desc& t);
void test_begin(const World& w, QueryInstance& q, const ages_envq_test_desc& t);
void test_evaluate(const World& w, QueryInstance& q, const ages_envq_test_desc& t, uint32_t i);  // no host needed
uint32_t test_requests_per_item(const World& w, const QueryInstance& q, const ages_envq_test_desc& t);
void test_request(const World& w, const QueryInstance& q, const ages_envq_test_desc& t, uint32_t i, uint32_t c,
                  ages_envq_host_request* r);
void test_result(const World& w, QueryInstance& q, const ages_envq_test_desc& t, uint32_t i, uint32_t c,
                 const ages_envq_host_result& res);

// Instance engine (instance.cpp): consume results, run until a request block is
// written, the budget is spent or the query finishes.
void query_step(const World& w, QueryInstance& q, StepIo& io);

}  // namespace envq
}  // namespace ages
