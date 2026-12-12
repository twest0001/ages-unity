/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* The phys character query provider must be layout-identical to the move system's
 * query provider (ages_phys.h "character query provider"). Compiled by
 * check_phys_headers.sh when native/systems/move/include/ages/ages_move.h exists. */
#include <stddef.h>
#include "ages/ages_phys.h"
#include "ages/ages_move.h"

#ifdef __cplusplus
#define PM_ASSERT(c, m) static_assert(c, m)
#else
#define PM_ASSERT(c, m) _Static_assert(c, m)
#endif
#define PM_SAME(P, M, f) PM_ASSERT(offsetof(P, f) == offsetof(M, f) && sizeof(((P*)0)->f) == sizeof(((M*)0)->f), #P "." #f)

PM_ASSERT(sizeof(ages_phys_char_query) == sizeof(ages_move_query), "query size");
PM_SAME(ages_phys_char_query, ages_move_query, character);
PM_SAME(ages_phys_char_query, ages_move_query, user);
PM_SAME(ages_phys_char_query, ages_move_query, character_index);
PM_SAME(ages_phys_char_query, ages_move_query, slot);
PM_SAME(ages_phys_char_query, ages_move_query, kind);
PM_SAME(ages_phys_char_query, ages_move_query, channel);
PM_SAME(ages_phys_char_query, ages_move_query, start);
PM_SAME(ages_phys_char_query, ages_move_query, flags);
PM_SAME(ages_phys_char_query, ages_move_query, end);
PM_SAME(ages_phys_char_query, ages_move_query, radius);
PM_SAME(ages_phys_char_query, ages_move_query, rotation);
PM_SAME(ages_phys_char_query, ages_move_query, half_height);
PM_SAME(ages_phys_char_query, ages_move_query, box_half);

PM_ASSERT(sizeof(ages_phys_char_hit) == sizeof(ages_move_hit), "hit size");
PM_SAME(ages_phys_char_hit, ages_move_hit, flags);
PM_SAME(ages_phys_char_hit, ages_move_hit, time);
PM_SAME(ages_phys_char_hit, ages_move_hit, distance);
PM_SAME(ages_phys_char_hit, ages_move_hit, location);
PM_SAME(ages_phys_char_hit, ages_move_hit, normal);
PM_SAME(ages_phys_char_hit, ages_move_hit, impact_point);
PM_SAME(ages_phys_char_hit, ages_move_hit, impact_normal);
PM_SAME(ages_phys_char_hit, ages_move_hit, penetration_depth);
PM_SAME(ages_phys_char_hit, ages_move_hit, walkable_slope_cos);
PM_SAME(ages_phys_char_hit, ages_move_hit, surface);
PM_SAME(ages_phys_char_hit, ages_move_hit, body);

PM_ASSERT(sizeof(ages_phys_char_query_result) == sizeof(ages_move_query_result), "result size");
PM_SAME(ages_phys_char_query_result, ages_move_query_result, hit_count);
PM_SAME(ages_phys_char_query_result, ages_move_query_result, flags);
PM_SAME(ages_phys_char_query_result, ages_move_query_result, hits);
PM_ASSERT(AGES_PHYS_CHAR_MAX_HITS == AGES_MOVE_MAX_HITS, "max hits");

PM_ASSERT(sizeof(ages_phys_char_provider) == sizeof(ages_move_query_provider), "provider size");
PM_SAME(ages_phys_char_provider, ages_move_query_provider, user);
PM_SAME(ages_phys_char_provider, ages_move_query_provider, query);

PM_ASSERT(AGES_PHYS_CHAR_QUERY_SWEEP_CAPSULE == AGES_MOVE_QUERY_SWEEP_CAPSULE, "kind");
PM_ASSERT(AGES_PHYS_CHAR_QUERY_SWEEP_BOX == AGES_MOVE_QUERY_SWEEP_BOX, "kind");
PM_ASSERT(AGES_PHYS_CHAR_QUERY_LINE == AGES_MOVE_QUERY_LINE, "kind");
PM_ASSERT(AGES_PHYS_CHAR_QUERY_OVERLAP == AGES_MOVE_QUERY_OVERLAP, "kind");
PM_ASSERT(AGES_PHYS_CHAR_QUERY_NAV_PROJECT == AGES_MOVE_QUERY_NAV_PROJECT, "kind");
PM_ASSERT(AGES_PHYS_CHAR_QF_INFLATE == AGES_MOVE_QF_INFLATE, "qf");
PM_ASSERT(AGES_PHYS_CHAR_HIT_BLOCKING == AGES_MOVE_HIT_BLOCKING, "hit flag");
PM_ASSERT(AGES_PHYS_CHAR_HIT_START_PENETRATING == AGES_MOVE_HIT_START_PENETRATING, "hit flag");
PM_ASSERT(AGES_PHYS_CHAR_HIT_NO_STEP_UP == AGES_MOVE_HIT_NO_STEP_UP, "hit flag");
PM_ASSERT(AGES_PHYS_CHAR_HIT_SLOPE_OVERRIDE == AGES_MOVE_HIT_SLOPE_OVERRIDE, "hit flag");
PM_ASSERT(AGES_PHYS_CHAR_HIT_DYNAMIC_BODY == AGES_MOVE_HIT_DYNAMIC_BODY, "hit flag");
PM_ASSERT(AGES_PHYS_CHAR_RESULT_OVERLAP_BLOCKED == AGES_MOVE_RESULT_OVERLAP_BLOCKED, "result flag");
PM_ASSERT(AGES_PHYS_CHAR_RESULT_NAV_FOUND == AGES_MOVE_RESULT_NAV_FOUND, "result flag");
PM_ASSERT(AGES_PHYS_CHAR_RESULT_TRUNCATED == AGES_MOVE_RESULT_TRUNCATED, "result flag");

/* The function types must be interchangeable (same parameters, same ABI). */
static ages_result AGES_CALL pm_fn(void* user, const ages_move_query* q, uint32_t n, ages_move_query_result* r)
{
    (void)user; (void)q; (void)n; (void)r;
    return AGES_OK;
}
int ages_phys_move_compat_check(void);
int ages_phys_move_compat_check(void)
{
    ages_phys_char_provider p;
    ages_move_query_provider m;
    m.user = 0;
    m.query = pm_fn;
    p.user = m.user;
    p.query = (ages_phys_char_query_fn)(void (*)(void))m.query;
    return p.query != 0;
}
