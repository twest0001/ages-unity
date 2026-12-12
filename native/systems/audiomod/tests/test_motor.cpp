// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Gear shifts of the RPM curve component and the rev limiter on the clutch.
#include "tests/am_fixture.hpp"

int main()
{
    Plugin p;
    ages_am_motor_component components[2] = {};
    components[0].kind = AGES_AM_MOTOR_REV_LIMITER;
    components[0].flags = AGES_AM_MF_ENABLED | AGES_AM_MF_LIMIT_ON_CLUTCH;
    components[0].sort_order = 2;
    components[0].p[AGES_AM_P_LIMIT_MAX_RPM] = 0.9f;
    components[0].p[AGES_AM_P_LIMIT_CLUTCHED_RECOVER_RPM] = 0.5f;
    components[0].p[AGES_AM_P_LIMIT_SIDE_SPEED] = 1.0f; /* gripping below this: the limiter stays off */
    components[1].kind = AGES_AM_MOTOR_RPM_CURVE;
    components[1].flags = AGES_AM_MF_ENABLED;
    components[1].sort_order = 1;
    components[1].gear_count = 2;
    const ages_am_gear gears[2] = {{1.0f, 36.0f, 0, 2}, {1.0f, 72.0f, 0, 2}}; /* km/h */
    const ages_am_curve_key keys[2] = {{0.0f, 0.2f}, {1.0f, 1.0f}};
    const ages_am_motor_desc desc = {sizeof(ages_am_motor_desc), 1u, components, gears, keys, 2u, 2u, 2u, 0u};
    ages_am_motor motor = {};
    CHECK(p.api->motor_create(p.ctx, &desc, &motor) == AGES_OK);

    ages_am_motor_input input = {};
    ages_am_motor_output out = {};
    const ages_am_motors_packet packet = {&motor, &input, &out, 0.1f, 1u};
    input.flags = AGES_AM_IN_CAN_SHIFT | AGES_AM_IN_DRIVING | AGES_AM_IN_GROUNDED;
    input.throttle = 1.0f;
    input.speed = 5.0f; /* 18 km/h: halfway through the first gear */
    CHECK(p.api->motors_update(p.ctx, &packet, 0, 1) == AGES_OK);
    CHECK(out.gear == 0);
    CHECK_NEAR(out.rpm, 0.6f, 1e-5);
    input.speed = 15.0f; /* 54 km/h */
    CHECK(p.api->motors_update(p.ctx, &packet, 0, 1) == AGES_OK);
    CHECK(out.gear == 1);
    CHECK(out.events & AGES_AM_EVENT_GEAR_UP);

    input.speed = 20.0f; /* the limiter runs after the curve and sees RPM 1.0 */
    input.flags |= AGES_AM_IN_CLUTCH;
    CHECK(p.api->motors_update(p.ctx, &packet, 0, 1) == AGES_OK);
    CHECK(out.events & AGES_AM_EVENT_REV_LIMIT);
    CHECK_NEAR(out.throttle, 0.0f, 1e-6);

    CHECK(p.api->motor_destroy(p.ctx, motor) == AGES_OK);
    CHECK(p.api->motors_update(p.ctx, &packet, 0, 1) == AGES_ERR_INVALID_HANDLE);
    return 0;
}
