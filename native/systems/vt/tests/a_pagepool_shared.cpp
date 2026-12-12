// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared page pool: three domains in one pool (virtual textures, virtual
// geometry streaming, virtual shadow maps), budgets, and the frame planner.
#include "a_common.hpp"

namespace {
const uint32_t VT = AGES_PAGEPOOL_DOMAIN_VT, VG = AGES_PAGEPOOL_DOMAIN_VG, VSM = AGES_PAGEPOOL_DOMAIN_VSM;

void domains_do_not_collide(const ages_host_api& host)
{
    ages_pagepool* pool = nullptr;
    ages_pagepool_slot ev;
    CHECK(ages_pagepool_create(&host, 9, &pool) == AGES_OK);   // 8 usable
    // The same (owner, address, level) in three domains lives in three slots.
    const uint32_t a = ages_pagepool_alloc(pool, VT, 1, 5, 0, 0, 0, &ev);
    const uint32_t b = ages_pagepool_alloc(pool, VG, 1, 5, 0, 0, 0, &ev);
    const uint32_t c = ages_pagepool_alloc(pool, VSM, 1, 5, 0, 0, 0, &ev);
    CHECK(a != b && b != c && a != c);
    CHECK(ages_pagepool_find(pool, VT, 5, 0, 0) == a);
    CHECK(ages_pagepool_find(pool, VG, 5, 0, 0) == b);
    CHECK(ages_pagepool_find(pool, VSM, 5, 0, 0) == c);
    CHECK(ages_pagepool_find(pool, AGES_PAGEPOOL_DOMAIN_USER, 5, 0, 0) == AGES_PAGEPOOL_NONE);
    CHECK(ages_pagepool_domain_used(pool, VT) == 1 && ages_pagepool_domain_used(pool, VG) == 1);
    ages_pagepool_slot s;
    ages_pagepool_get(pool, b, &s);
    CHECK(AGES_PAGEPOOL_FLAGS_DOMAIN(s.flags) == VG);
    // Locking and freeing keep the per-domain counts.
    ages_pagepool_lock(pool, c);
    CHECK(ages_pagepool_domain_locked(pool, VSM) == 1 && ages_pagepool_num_locked(pool) == 1);
    ages_pagepool_free(pool, c);
    CHECK(ages_pagepool_domain_locked(pool, VSM) == 0 && ages_pagepool_domain_used(pool, VSM) == 0);
    // Restore keeps the domain.
    s.flags = AGES_PAGEPOOL_SLOT_USED | (VG << AGES_PAGEPOOL_DOMAIN_SHIFT);
    s.owner = 9; s.vaddress = 3; s.level = 0; s.last_frame = 4;
    CHECK(ages_pagepool_restore(pool, 7, &s) == AGES_OK);
    CHECK(ages_pagepool_find(pool, VG, 9, 3, 0) == 7 && ages_pagepool_find(pool, VT, 9, 3, 0) == AGES_PAGEPOOL_NONE);
    CHECK(ages_pagepool_domain_used(pool, VG) == 2);
    ages_pagepool_destroy(pool);
}

void budgets(const ages_host_api& host)
{
    ages_pagepool* pool = nullptr;
    ages_pagepool_slot ev;
    CHECK(ages_pagepool_create(&host, 11, &pool) == AGES_OK);   // 10 usable
    CHECK(ages_pagepool_set_budget(pool, VT, 20, 0) == AGES_ERR_INVALID_ARG);   // more than the pool
    CHECK(ages_pagepool_set_budget(pool, 9, 0, 0) == AGES_ERR_INVALID_ARG);
    CHECK(ages_pagepool_set_budget(pool, VG, 5, 3) == AGES_ERR_INVALID_ARG);    // min above max
    CHECK(ages_pagepool_set_budget(pool, VSM, 4, 0) == AGES_OK);                // 4 reserved for shadows
    CHECK(ages_pagepool_set_budget(pool, VG, 0, 3) == AGES_OK);                 // geometry capped at 3

    // Geometry at its cap replaces its own oldest page, even when others are older.
    uint32_t vt_slots[10], n = 0;
    for (uint32_t i = 0; i < 6; ++i)
        vt_slots[n++] = ages_pagepool_alloc(pool, VT, 1, 1, i, 0, 0, &ev);   // frames 1
    CHECK(ages_pagepool_num_used(pool) == 6);
    uint32_t g[3];
    for (uint32_t i = 0; i < 3; ++i)
        g[i] = ages_pagepool_alloc(pool, VG, 10 + i, 2, i, 0, 0, &ev);
    CHECK(ages_pagepool_domain_used(pool, VG) == 3);
    const uint32_t g3 = ages_pagepool_alloc(pool, VG, 20, 2, 3, 0, 0, &ev);
    CHECK(g3 == g[0] && AGES_PAGEPOOL_FLAGS_DOMAIN(ev.flags) == VG && ev.vaddress == 0);   // its own oldest
    CHECK(ages_pagepool_domain_used(pool, VG) == 3);

    // Pool is full (6 + 3 + ... = 9 of 10); fill the last slot for shadows, then
    // textures may never push shadows below their reserved 4.
    const uint32_t m = ages_pagepool_alloc(pool, VSM, 21, 3, 0, 0, 0, &ev);
    CHECK(m != AGES_PAGEPOOL_NONE && ages_pagepool_num_used(pool) == 10);
    // Textures keep allocating: they replace texture pages and geometry pages,
    // never the single shadow page below the minimum.
    for (uint32_t i = 0; i < 40; ++i) {
        const uint32_t s = ages_pagepool_alloc(pool, VT, 30 + i, 1, 100 + i, 0, 0, &ev);
        CHECK(s != AGES_PAGEPOOL_NONE && s != m);
        CHECK(AGES_PAGEPOOL_FLAGS_DOMAIN(ev.flags) != VSM);
    }
    CHECK(ages_pagepool_domain_used(pool, VSM) == 1);
    // Once shadows hold more than their minimum they can be replaced again.
    for (uint32_t i = 1; i < 6; ++i)
        CHECK(ages_pagepool_alloc(pool, VSM, 100 + i, 3, i, 0, 0, &ev) != AGES_PAGEPOOL_NONE);
    CHECK(ages_pagepool_domain_used(pool, VSM) >= 4);
    uint32_t vsm_before = ages_pagepool_domain_used(pool, VSM);
    for (uint32_t i = 0; i < 40; ++i)
        ages_pagepool_alloc(pool, VT, 200 + i, 1, 500 + i, 0, 0, &ev);
    CHECK(ages_pagepool_domain_used(pool, VSM) >= 4 && ages_pagepool_domain_used(pool, VSM) <= vsm_before);
    (void)vt_slots;

    // A capped domain whose pages are all locked gets nothing.
    ages_pagepool* small = nullptr;
    CHECK(ages_pagepool_create(&host, 6, &small) == AGES_OK);
    CHECK(ages_pagepool_set_budget(small, VG, 0, 2) == AGES_OK);
    const uint32_t x = ages_pagepool_alloc(small, VG, 1, 1, 0, 0, 1, &ev);
    const uint32_t y = ages_pagepool_alloc(small, VG, 1, 1, 1, 0, 1, &ev);
    CHECK(x != AGES_PAGEPOOL_NONE && y != AGES_PAGEPOOL_NONE);
    CHECK(ages_pagepool_alloc(small, VG, 2, 1, 2, 0, 0, &ev) == AGES_PAGEPOOL_NONE);
    CHECK(!ages_pagepool_any_free(small, VG, 99, 0));
    CHECK(ages_pagepool_any_free(small, VT, 99, 0));
    ages_pagepool_destroy(small);
    ages_pagepool_destroy(pool);
}

void planner(const ages_host_api& host)
{
    ages_pagepool* pool = nullptr;
    CHECK(ages_pagepool_create(&host, 7, &pool) == AGES_OK);   // 6 usable
    ages_pagepool_request req[8];
    for (uint32_t i = 0; i < 8; ++i)
        req[i] = {1u, i, 0u, i};   // priority = index: the last one is the most wanted
    ages_pagepool_load loads[8];
    ages_pagepool_plan plan;
    CHECK(ages_pagepool_plan_frame(pool, VG, 1, 0, 3, req, 8, loads, 8, &plan) == AGES_OK);
    CHECK(plan.resident == 0 && plan.loads == 3 && plan.deferred == 5);
    CHECK(loads[0].request == 7 && loads[1].request == 6 && loads[2].request == 5);   // best first
    CHECK(loads[0].evicted.flags == 0);
    for (uint32_t i = 0; i < 3; ++i)
        CHECK(ages_pagepool_find(pool, VG, 1, req[loads[i].request].vaddress, 0) == loads[i].slot);

    // Next frame: those three are resident, three more fit, the rest wait.
    CHECK(ages_pagepool_plan_frame(pool, VG, 2, 0, 8, req, 8, loads, 8, &plan) == AGES_OK);
    CHECK(plan.resident == 3 && plan.loads == 3 && plan.deferred == 2);
    CHECK(ages_pagepool_num_used(pool) == 6);

    // Pool full and everything used this frame: nothing can be taken inside the threshold.
    CHECK(ages_pagepool_plan_frame(pool, VG, 3, 15, 8, req, 8, loads, 8, &plan) == AGES_OK);
    CHECK(plan.loads == 0 && plan.deferred == 2);
    // Later the oldest go, and a page listed twice is loaded once.
    ages_pagepool_request again[3] = {{1u, 100u, 0u, 5u}, {1u, 100u, 0u, 9u}, {1u, 101u, 0u, 1u}};
    CHECK(ages_pagepool_plan_frame(pool, VG, 40, 15, 8, again, 3, loads, 8, &plan) == AGES_OK);
    CHECK(plan.loads == 2 && loads[0].request == 1 && loads[1].request == 2);
    CHECK(loads[0].evicted.flags & AGES_PAGEPOOL_SLOT_USED);
    // The load list is a hard limit, and bad arguments are refused.
    CHECK(ages_pagepool_plan_frame(pool, VG, 90, 0, 8, req, 8, loads, 1, &plan) == AGES_OK && plan.loads == 1);
    CHECK(ages_pagepool_plan_frame(pool, 7, 90, 0, 8, req, 8, loads, 8, &plan) == AGES_ERR_INVALID_ARG);
    CHECK(ages_pagepool_plan_frame(pool, VG, 90, 0, 8, nullptr, 8, loads, 8, &plan) == AGES_ERR_INVALID_ARG);
    ages_pagepool_destroy(pool);
}
}   // namespace

int main()
{
    const ages_host_api host = a_test::host();
    domains_do_not_collide(host);
    budgets(host);
    planner(host);
    return a_test::done("a_pagepool_shared");
}
