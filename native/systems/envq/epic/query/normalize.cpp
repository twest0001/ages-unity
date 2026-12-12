// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Private/EnvironmentQuery/EnvQueryTest.cpp (NormalizeItemScores)
//           Engine/Source/Runtime/AIModule/Private/EnvironmentQuery/EnvQueryInstance.cpp (NormalizeScores, SortScores)
//           Engine/Source/Runtime/AIModule/Classes/EnvironmentQuery/EnvQueryTypes.h (FItemIterator, FEnvQueryItem::operator<)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "types.hpp"

namespace ages {
namespace envq {

void acc_reset(ItemAcc& a)
{
    a.score = 0.0f;
    a.num_passed = 0;
    a.num_tests = 0;
    a.passed = 1;
    a.forced = 0;
}

static void acc_set_internal(ItemAcc& a, int32_t op, float score)
{
    switch (op) {
    case AGES_ENVQ_CONTEXT_SCORE_AVERAGE: a.score += score; break;
    case AGES_ENVQ_CONTEXT_SCORE_MIN:
        if (!a.num_passed || a.score > score) a.score = score;
        break;
    case AGES_ENVQ_CONTEXT_SCORE_MAX:
        if (!a.num_passed || a.score < score) a.score = score;
        break;
    case AGES_ENVQ_CONTEXT_SCORE_MULTIPLY: a.score = a.num_tests == 0 ? score : a.score * score; break;
    default: break;
    }
}

void acc_set_float(ItemAcc& a, const ages_envq_test_desc& t, float score, float min, float max)
{
    if (a.forced) return;
    bool passed = true;
    if (t.purpose != AGES_ENVQ_PURPOSE_SCORE) {
        switch (t.filter_type) {
        case AGES_ENVQ_FILTER_MAXIMUM: passed = score <= max; break;
        case AGES_ENVQ_FILTER_MINIMUM: passed = score >= min; break;
        case AGES_ENVQ_FILTER_RANGE: passed = score >= min && score <= max; break;
        default: passed = false; break;
        }
    }
    if (passed) {
        acc_set_internal(a, t.context_score_op, score);
        ++a.num_passed;
    }
    ++a.num_tests;
}

void acc_set_bool(ItemAcc& a, const ages_envq_test_desc& t, bool score, bool expected)
{
    if (a.forced) return;
    const bool passed = t.filter_type == AGES_ENVQ_FILTER_MATCH && score == expected;
    // A non-filtering test still counts a mismatch, with a different score.
    if (passed || t.purpose == AGES_ENVQ_PURPOSE_SCORE) {
        acc_set_internal(a, t.context_score_op, passed ? 1.0f : 0.0f);
        ++a.num_passed;
    }
    ++a.num_tests;
}

void acc_force(ItemAcc& a, bool passed, float score)
{
    a.forced = 1;
    a.passed = passed ? 1 : 0;
    a.score = score;
}

void acc_check_passed(ItemAcc& a, const ages_envq_test_desc& t)
{
    if (a.forced) return;
    if (a.num_tests == 0)
        a.passed = 0;
    else if (t.purpose == AGES_ENVQ_PURPOSE_SCORE)
        a.passed = 1;
    else if (t.context_filter_op == AGES_ENVQ_CONTEXT_FILTER_ALL_PASS)
        a.passed = a.passed && a.num_passed == a.num_tests;
    else
        a.passed = a.passed && a.num_passed > 0;
}

void normalize_item_scores(QueryInstance& q, const ages_envq_test_desc& t)
{
    if (t.purpose == AGES_ENVQ_PURPOSE_FILTER) return;
    const float factor = value_of(q, t.scoring_factor);

    float min = t.normalization_type == AGES_ENVQ_NORMALIZATION_ABSOLUTE ? 0.0f : kBigNumber;
    float max = -kBigNumber;
    if (t.clamp_min_type == AGES_ENVQ_CLAMP_FILTER_THRESHOLD)
        min = value_of(q, t.float_min);
    else if (t.clamp_min_type == AGES_ENVQ_CLAMP_SPECIFIED)
        min = value_of(q, t.clamp_min);
    if (t.clamp_max_type == AGES_ENVQ_CLAMP_FILTER_THRESHOLD)
        max = value_of(q, t.float_max);
    else if (t.clamp_max_type == AGES_ENVQ_CLAMP_SPECIFIED)
        max = value_of(q, t.clamp_max);

    const uint32_t count = q.items.size();
    if (t.clamp_min_type == AGES_ENVQ_CLAMP_NONE || t.clamp_max_type == AGES_ENVQ_CLAMP_NONE) {
        for (uint32_t i = 0; i < count; ++i) {
            if (q.items[i].discarded) continue;
            const float v = q.values[i];
            if (v == kSkippedValue) continue;
            if (t.clamp_min_type == AGES_ENVQ_CLAMP_NONE && v < min) min = v;
            if (t.clamp_max_type == AGES_ENVQ_CLAMP_NONE && v > max) max = v;
        }
    }
    if (min == max) return;

    const float target = (t.flags & AGES_ENVQ_TEST_DEFINE_REFERENCE) ? value_of(q, t.reference) : max;
    const float to_min = __builtin_fabsf(target - min);
    const float to_max = __builtin_fabsf(target - max);
    const float span = to_min > to_max ? to_min : to_max;
    const float weight = __builtin_fabsf(factor);
    for (uint32_t i = 0; i < count; ++i) {
        Item& item = q.items[i];
        if (item.discarded) continue;
        float weighted = 0.0f;
        const float v = q.values[i];
        if (v != kSkippedValue) {
            const float clamped = v < min ? min : (v < max ? v : max);
            const float d = __builtin_fabsf(target - clamped) / span;
            const float n = factor >= 0.0f ? 1.0f - d : d;
            switch (t.score_equation) {
            case AGES_ENVQ_SCORE_LINEAR: weighted = weight * n; break;
            case AGES_ENVQ_SCORE_INVERSE_LINEAR: weighted = weight * (1.0f - n); break;
            case AGES_ENVQ_SCORE_SQUARE: weighted = weight * (n * n); break;
            case AGES_ENVQ_SCORE_SQUARE_ROOT: weighted = weight * dmath::sqrt(n); break;
            case AGES_ENVQ_SCORE_CONSTANT: weighted = n > 0.0f ? weight : 0.0f; break;
            default: break;
            }
        }
        if (q.debug()) q.debug_values[(item.index * q.s.test_cap + q.s.test_pos) * 2 + 1] = weighted;
        item.score += weighted;
    }
}

void normalize_scores(QueryInstance& q)
{
    // The first valid_count items are the valid ones (sorted).
    float min = 0.0f;
    float max = -kBigNumber;
    const uint32_t n = q.s.valid_count;
    for (uint32_t i = 0; i < n; ++i) {
        const float s = q.items[i].score;
        if (s < min) min = s;
        if (s > max) max = s;
    }
    if (min == max) {
        const float s = min == 0.0f ? 0.0f : 1.0f;
        for (uint32_t i = 0; i < n; ++i) q.items[i].score = s;
    } else {
        const float range = max - min;
        for (uint32_t i = 0; i < n; ++i) q.items[i].score = (q.items[i].score - min) / range;
    }
}

// FEnvQueryItem::operator<, reversed: valid first, higher score first, then the
// later generated item first.
static bool ranks_before(const Item& a, const Item& b)
{
    if (a.discarded != b.discarded) return !a.discarded;
    if (a.score != b.score) return a.score > b.score;
    return a.index > b.index;
}

static void sift_down(Item* v, uint32_t root, uint32_t n)
{
    for (;;) {
        uint32_t child = root * 2 + 1;
        if (child >= n) return;
        // Heap ordered with the worst item on top.
        if (child + 1 < n && ranks_before(v[child], v[child + 1])) ++child;
        if (!ranks_before(v[root], v[child])) return;
        const Item t = v[root];
        v[root] = v[child];
        v[child] = t;
        root = child;
    }
}

void sort_scores(QueryInstance& q)
{
    Item* v = q.items.data();
    uint32_t n = q.items.size();
    for (uint32_t i = n / 2; i-- > 0;) sift_down(v, i, n);
    while (n > 1) {
        --n;
        const Item t = v[0];
        v[0] = v[n];
        v[n] = t;
        sift_down(v, 0, n);
    }
}

}  // namespace envq
}  // namespace ages
