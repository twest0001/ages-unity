// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Priority per payload kind, listener interpolation, shapes and source gain.
#include "tests/am_fixture.hpp"

static ages_am_zone zone(uint32_t id, uint32_t payload, int32_t priority, float exterior_volume)
{
    ages_am_zone z = {};
    z.size = sizeof z;
    z.version = 1;
    z.id = id;
    z.flags = AGES_AM_ZONE_FLAG_ENABLED;
    z.payload = payload;
    z.priority = priority;
    z.shape = AGES_AM_SHAPE_SPHERE;
    z.rotation = {0, 0, 0, 1};
    z.half_extents = {2, 2, 2};
    z.exterior_volume = exterior_volume;
    z.interior_volume = 1.0f;
    z.exterior_lpf = 1000.0f;
    z.interior_lpf = 20000.0f;
    return z;
}

int main()
{
    Plugin p;
    Bank bank;
    p.bank(1, bank);
    const ages_am_world w = p.world(1);
    const ages_am_zone low = zone(1, AGES_AM_ZONE_VOLUME | AGES_AM_ZONE_FILTER, 0, 0.5f);
    const ages_am_zone high = zone(2, AGES_AM_ZONE_VOLUME, 1, 0.2f);
    CHECK(p.api->zone_set(p.ctx, w, &low) == AGES_OK);
    CHECK(p.api->zone_set(p.ctx, w, &high) == AGES_OK);

    const ages_vec3 centre = {0, 0, 0};
    ages_am_listener_state s = {};
    CHECK(p.api->listener_update(p.ctx, w, &centre, 0.1, &s) == AGES_OK);
    CHECK(s.inside_count == 2);
    CHECK_NEAR(s.exterior_volume, 0.2f, 1e-5);
    CHECK_NEAR(s.exterior_lpf, 1000.0f, 1e-3); /* only the low zone filters */

    const ages_vec3 outside = {10, 0, 0};
    ages_am_source_state source = {};
    CHECK(p.api->zones_sources(p.ctx, w, &outside, &source, 0, 1) == AGES_OK);
    CHECK_NEAR(source.gain, 0.2f, 1e-5);
    CHECK_NEAR(source.lpf, 1000.0f, 1e-3);

    ages_am_zone slow = zone(2, AGES_AM_ZONE_VOLUME, 1, 0.2f);
    slow.interior_volume = 0.0f;
    slow.interior_time = 2.0f;
    CHECK(p.api->zone_set(p.ctx, w, &slow) == AGES_OK);
    CHECK(p.api->listener_update(p.ctx, w, &centre, 0.1, &s) == AGES_OK);
    CHECK_NEAR(s.interior_volume, 1.0f, 1e-5);
    CHECK(p.api->listener_update(p.ctx, w, &centre, 1.0, &s) == AGES_OK);
    CHECK_NEAR(s.interior_volume, 0.5f, 1e-5);

    /* A box turned 45 degrees about up: 1.3 along x is inside, 0.9 along x and z is not. */
    CHECK(p.api->zone_remove(p.ctx, w, 1) == AGES_OK);
    CHECK(p.api->zone_remove(p.ctx, w, 2) == AGES_OK);
    CHECK(p.api->zone_remove(p.ctx, w, 2) == AGES_ERR_NOT_FOUND);
    ages_am_zone box = zone(3, AGES_AM_ZONE_VOLUME, 0, 1.0f);
    box.shape = AGES_AM_SHAPE_BOX;
    box.half_extents = {1, 1, 1};
    box.rotation = {0, 0.3826834f, 0, 0.9238795f};
    CHECK(p.api->zone_set(p.ctx, w, &box) == AGES_OK);
    const ages_vec3 along_x = {1.3f, 0, 0}, corner = {0.9f, 0, 0.9f};
    CHECK(p.api->listener_update(p.ctx, w, &along_x, 0.1, &s) == AGES_OK && s.inside_count == 1);
    CHECK(p.api->listener_update(p.ctx, w, &corner, 0.1, &s) == AGES_OK);
    CHECK(s.inside_count == 0); /* 1.27 along one local axis */
    return 0;
}
