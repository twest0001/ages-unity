/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* vehicle_headers_check.c - compile check for the vehicle contract header.
 * Built as C11 and as C++17 (gcc, clang, MinGW) with -Wall -Wextra -Wpedantic
 * -Wpadded -Werror: any implicit padding or size drift fails the build. The
 * AGES_ASSERT_SIZE lines in the header pin every struct size.
 * Our own code. */
#include "ages/ages_vehicle.h" /* native/systems/vehicle/include */
#include <stddef.h>

/* 8-byte fields must sit on 8-byte offsets (ages_abi.h layout rule). */
#define CHECK_ALIGN8(T, f) AGES_STATIC_ASSERT(offsetof(T, f) % 8 == 0, #T "." #f " not 8-aligned")
CHECK_ALIGN8(ages_vehicle_curve, points);
CHECK_ALIGN8(ages_vehicle_wheel_desc, lateral_slip_graph);
CHECK_ALIGN8(ages_vehicle_engine_desc, torque_curve);
CHECK_ALIGN8(ages_vehicle_steering_desc, speed_curve);
CHECK_ALIGN8(ages_vehicle_input_rate, custom);
CHECK_ALIGN8(ages_vehicle_desc, wheels);
CHECK_ALIGN8(ages_vehicle_desc, engine);
CHECK_ALIGN8(ages_vehicle_desc, transmission);
CHECK_ALIGN8(ages_vehicle_desc, steering);
CHECK_ALIGN8(ages_vehicle_desc, aerofoils);
CHECK_ALIGN8(ages_vehicle_desc, thrusters);
CHECK_ALIGN8(ages_vehicle_desc, arcade);
CHECK_ALIGN8(ages_vehicle_desc, input);
CHECK_ALIGN8(ages_vehicle_step_desc, vehicles);
CHECK_ALIGN8(ages_vehicle_step_desc, inputs);
CHECK_ALIGN8(ages_vehicle_step_desc, bodies);
CHECK_ALIGN8(ages_vehicle_telemetry, user);
CHECK_ALIGN8(ages_vehicle_event, vehicle);
CHECK_ALIGN8(ages_vehicle_event, user);
CHECK_ALIGN8(ages_vehicle_api, world_create);

/* RANGE calls take no by-value struct larger than 8 bytes (Burst BC1064):
 * handles are the only by-value structs, and they are 8 bytes. */
AGES_STATIC_ASSERT(sizeof(ages_vehicle_world) == 8, "handle size");
AGES_STATIC_ASSERT(sizeof(ages_vehicle_handle) == 8, "handle size");

int ages_vehicle_headers_check(void);
int ages_vehicle_headers_check(void)
{
    ages_vehicle_api v;
    v.size = (uint32_t)sizeof v;
    v.version = AGES_VEHICLE_API_MINOR;
    return (int)(v.size + v.version);
}
