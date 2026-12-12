// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Private/EnvironmentQuery/EnvQueryManager.cpp (CreateQueryInstance test order,
//           EnvQueryTestSort::FAllMatching); the test constructors' Cost and SetWorkOnFloatValues
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "types.hpp"

namespace ages {
namespace envq {

bool test_works_on_floats(const ages_envq_test_desc& t)
{
    switch (t.kind) {
    case AGES_ENVQ_TEST_DISTANCE:
    case AGES_ENVQ_TEST_DOT: return true;
    case AGES_ENVQ_TEST_PATHFINDING:
    case AGES_ENVQ_TEST_PATHFINDING_BATCH: return t.mode != AGES_ENVQ_PATH_EXIST;
    case AGES_ENVQ_TEST_HOST: return !(t.flags & AGES_ENVQ_TEST_BOOL_RESULT);
    default: return false;
    }
}

int32_t test_default_cost(int32_t kind)
{
    switch (kind) {
    case AGES_ENVQ_TEST_DISTANCE:
    case AGES_ENVQ_TEST_DOT:
    case AGES_ENVQ_TEST_TAGS: return AGES_ENVQ_COST_LOW;
    case AGES_ENVQ_TEST_PROJECT:
    case AGES_ENVQ_TEST_VOLUME: return AGES_ENVQ_COST_MEDIUM;
    default: return AGES_ENVQ_COST_HIGH;
    }
}

void sort_tests(const ages_envq_test_desc* tests, uint32_t first, uint32_t count, bool auto_sort, bool single_result,
                uint32_t* out)
{
    const bool single = single_result && auto_sort;
    uint32_t expensive = UINT32_MAX;
    int32_t highest = AGES_ENVQ_COST_LOW;
    // Walked from the last test down, as 5.9 does: on equal cost the later
    // filter is the one moved to the end.
    for (uint32_t i = count; i-- > 0;) {
        const ages_envq_test_desc& t = tests[first + i];
        if (single && t.purpose == AGES_ENVQ_PURPOSE_FILTER && (highest < t.cost || expensive == UINT32_MAX)) {
            highest = t.cost;
            expensive = first + i;
        }
    }
    uint32_t n = 0;
    for (uint32_t i = 0; i < count; ++i)
        if (first + i != expensive) out[n++] = first + i;
    if (auto_sort) {
        // Stable insertion sort: filters first, then cheaper first.
        for (uint32_t i = 1; i < n; ++i) {
            const uint32_t v = out[i];
            const bool filter = tests[v].purpose != AGES_ENVQ_PURPOSE_SCORE;
            uint32_t j = i;
            for (; j > 0; --j) {
                const ages_envq_test_desc& p = tests[out[j - 1]];
                const bool p_filter = p.purpose != AGES_ENVQ_PURPOSE_SCORE;
                const bool before = filter != p_filter ? filter : tests[v].cost < p.cost;
                if (!before) break;
                out[j] = out[j - 1];
            }
            out[j] = v;
        }
    }
    if (expensive != UINT32_MAX) out[n++] = expensive;
}

}  // namespace envq
}  // namespace ages
