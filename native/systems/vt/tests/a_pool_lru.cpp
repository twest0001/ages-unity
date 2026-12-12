// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Page pool: replacement order, locked pages, lookup and restore.
#include "a_common.hpp"

int main()
{
    const ages_host_api host = a_test::host();
    ages_vt_epic_pool* pool = nullptr;
    ages_vt_epic_slot evicted;
    CHECK(ages_vt_epic_pool_create(&host, 5, &pool) == AGES_OK);   // 4 usable slots
    CHECK(ages_vt_epic_pool_num_slots(pool) == 4);

    // Empty slots are free at frame 0 and slot 0 is never handed out.
    uint32_t slot[4];
    for (uint32_t i = 0; i < 4; ++i) {
        CHECK(ages_vt_epic_pool_any_free(pool, i, 0));
        slot[i] = ages_vt_epic_pool_alloc(pool, i + 1, 7, i, 0, 0, &evicted);
        CHECK(slot[i] != 0 && slot[i] != AGES_VT_EPIC_NONE && evicted.flags == 0);
    }
    CHECK(ages_vt_epic_pool_num_used(pool) == 4);
    for (uint32_t i = 0; i < 4; ++i)
        CHECK(ages_vt_epic_pool_find(pool, 7, i, 0) == slot[i]);
    CHECK(!ages_vt_epic_pool_any_free(pool, 10, 15));   // all used too recently
    CHECK(ages_vt_epic_pool_any_free(pool, 100, 15));

    // The least recently used one goes first.
    ages_vt_epic_pool_touch(pool, 20, slot[0]);
    uint32_t s = ages_vt_epic_pool_alloc(pool, 30, 7, 100, 0, 0, &evicted);
    CHECK(s == slot[1] && evicted.vaddress == 1 && (evicted.flags & AGES_VT_EPIC_SLOT_USED));
    CHECK(ages_vt_epic_pool_find(pool, 7, 1, 0) == AGES_VT_EPIC_NONE);

    // Among equal frames the finer level goes first.
    for (uint32_t i = 1; i <= 4; ++i) ages_vt_epic_pool_free(pool, i);
    CHECK(ages_vt_epic_pool_num_used(pool) == 0);
    const uint32_t coarse = ages_vt_epic_pool_alloc(pool, 1, 1, 0, 2, 0, &evicted);
    const uint32_t fine = ages_vt_epic_pool_alloc(pool, 1, 1, 16, 0, 0, &evicted);
    ages_vt_epic_pool_alloc(pool, 2, 1, 32, 1, 0, &evicted);
    ages_vt_epic_pool_alloc(pool, 2, 1, 48, 1, 0, &evicted);
    s = ages_vt_epic_pool_alloc(pool, 9, 1, 64, 0, 0, &evicted);
    CHECK(s == fine && s != coarse);

    // Nearest resident page: the address itself or an aligned ancestor.
    uint32_t level = 99;
    CHECK(ages_vt_epic_pool_find_nearest(pool, 1, 5, 0, 4, &level) == coarse && level == 2);
    CHECK(ages_vt_epic_pool_find_nearest(pool, 2, 5, 0, 4, &level) == AGES_VT_EPIC_NONE);

    // Locked pages are never replaced.
    ages_vt_epic_pool_lock(pool, coarse);
    CHECK(ages_vt_epic_pool_num_locked(pool) == 1);
    for (uint32_t i = 0; i < 16; ++i)
        CHECK(ages_vt_epic_pool_alloc(pool, 20 + i, 3, i, 0, 0, &evicted) != coarse);
    for (uint32_t i = 1; i <= 4; ++i)
        if (i != coarse) ages_vt_epic_pool_lock(pool, i);
    CHECK(ages_vt_epic_pool_alloc(pool, 100, 3, 200, 0, 0, &evicted) == AGES_VT_EPIC_NONE);
    CHECK(!ages_vt_epic_pool_any_free(pool, 100, 0));
    ages_vt_epic_pool_unlock(pool, 101, coarse);
    CHECK(ages_vt_epic_pool_alloc(pool, 200, 3, 200, 0, 0, &evicted) == coarse);

    // Restore refuses bad and duplicate entries.
    for (uint32_t i = 1; i <= 4; ++i) ages_vt_epic_pool_free(pool, i);
    ages_vt_epic_slot in = {};
    in.owner = 2; in.vaddress = 4; in.level = 1; in.last_frame = 5;
    in.flags = AGES_VT_EPIC_SLOT_USED | AGES_VT_EPIC_SLOT_LOCKED;
    CHECK(ages_vt_epic_pool_restore(pool, 0, &in) == AGES_ERR_CORRUPT_DATA);
    CHECK(ages_vt_epic_pool_restore(pool, 9, &in) == AGES_ERR_CORRUPT_DATA);
    CHECK(ages_vt_epic_pool_restore(pool, 3, &in) == AGES_OK);
    CHECK(ages_vt_epic_pool_restore(pool, 3, &in) == AGES_ERR_CORRUPT_DATA);
    CHECK(ages_vt_epic_pool_restore(pool, 2, &in) == AGES_ERR_CORRUPT_DATA);
    CHECK(ages_vt_epic_pool_num_locked(pool) == 1 && ages_vt_epic_pool_find(pool, 2, 4, 1) == 3);

    ages_vt_epic_pool_destroy(pool);
    return a_test::done("a_pool_lru");
}
