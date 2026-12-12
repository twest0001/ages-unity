/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_vehicle.h - wheeled vehicle simulation: tyres, suspension, engine,
 * transmission, differential, steering, aerodynamics, aerofoils, thrusters and
 * arcade assists. Public C API of the "vehicle" system library.
 * Design: docs/systems/vehicle/DESIGN.md.
 *
 * The library owns no rigid body. Each fixed step the host passes the chassis
 * body state, runs the wheel ground traces the library asks for, and applies
 * the force and torque the library returns. So any rigid-body backend works:
 * an engine rigid body, a "phys" body, or the CLI's test integrator.
 *
 * Units and axes (DESIGN section 8). Scene quantities are in the host's space
 * and units: positions, offsets, radii, lengths, velocities, accelerations,
 * forces (kg * unit / s^2) and torques (kg * unit^2 / s^2). Tuning constants
 * that carry a physical unit are SI and say so: N*m, N/m, N/rad, N, m^2, m/s.
 * Angles are degrees in setups and radians in outputs, as marked. Vehicle-local
 * vectors are in the host's space at the chassis' identity pose, so
 * ages_space.forward / right / up are the vehicle's forward, right and up.
 * Positive steering turns toward +right. Angular vectors (angular velocity,
 * torque, angular acceleration) follow the host's handedness, like its own
 * physics does.
 *
 * Threading (docs/ARCHITECTURE.md section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ and RANGE calls;
 *   RANGE job-safe over a disjoint index range; no allocation, no callbacks.
 *
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_VEHICLE_H
#define AGES_VEHICLE_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_VEHICLE_API_MAJOR 1u
#define AGES_VEHICLE_API_MINOR 0u
#define AGES_VEHICLE_STATE_SCHEMA 1u

/* Limits (also answered by desc->query). */
#define AGES_VEHICLE_MAX_WORLDS 64u
#define AGES_VEHICLE_MAX_VEHICLES 65536u    /* live vehicles per world */
#define AGES_VEHICLE_MAX_WHEELS 16u         /* per vehicle */
#define AGES_VEHICLE_MAX_FORWARD_GEARS 16u
#define AGES_VEHICLE_MAX_REVERSE_GEARS 4u
#define AGES_VEHICLE_MAX_AEROFOILS 16u      /* per vehicle */
#define AGES_VEHICLE_MAX_THRUSTERS 16u      /* per vehicle */
#define AGES_VEHICLE_MAX_CURVE_POINTS 64u   /* per curve */

AGES_DEFINE_HANDLE(ages_vehicle_world);
AGES_DEFINE_HANDLE(ages_vehicle_handle);

/* ---- curves ------------------------------------------------------------- */

/* Points sorted by x. The library samples a curve once, at create or set_desc,
 * into the evenly spaced graph the simulation evaluates (piecewise linear,
 * clamped at both ends). Each user says what x and y mean. */
typedef struct ages_vehicle_curve_point {
    float x;
    float y;
} ages_vehicle_curve_point;
AGES_ASSERT_SIZE(ages_vehicle_curve_point, 8);

typedef struct ages_vehicle_curve {
    const ages_vehicle_curve_point* points; /* copied; null when count == 0 */
    uint32_t count;                         /* 0..AGES_VEHICLE_MAX_CURVE_POINTS; 0 = not set */
    uint32_t _pad0;
} ages_vehicle_curve;
AGES_ASSERT_SIZE(ages_vehicle_curve, 16);

/* ---- setup -------------------------------------------------------------- */
/* Setup structs without a size/version header are versioned by
 * ages_vehicle_desc.version. desc_defaults fills any of them with the
 * defaults listed in DESIGN section 4.3. */

/* ages_vehicle_wheel_desc.flags */
#define AGES_VEHICLE_WHEEL_STEERING         1u  /* turned by steering input */
#define AGES_VEHICLE_WHEEL_BRAKE            2u  /* braked by brake input */
#define AGES_VEHICLE_WHEEL_HANDBRAKE        4u  /* braked by handbrake input */
#define AGES_VEHICLE_WHEEL_ENGINE           8u  /* driven (the differential may override) */
#define AGES_VEHICLE_WHEEL_ABS             16u  /* anti-lock braking */
#define AGES_VEHICLE_WHEEL_TRACTION_CONTROL 32u /* straight-line traction control */

/* ages_vehicle_wheel_desc.axle */
#define AGES_VEHICLE_AXLE_UNDEFINED 0
#define AGES_VEHICLE_AXLE_FRONT     1
#define AGES_VEHICLE_AXLE_REAR      2

/* ages_vehicle_wheel_desc.sweep_shape */
#define AGES_VEHICLE_SWEEP_RAY    0
#define AGES_VEHICLE_SWEEP_SPHERE 1 /* a sphere of the wheel radius */

/* ages_vehicle_wheel_desc.external_torque_combine: how torques set with
 * vehicle_set_wheel_torques combine with the simulated ones. */
#define AGES_VEHICLE_TORQUE_COMBINE_NONE     0 /* external torques ignored */
#define AGES_VEHICLE_TORQUE_COMBINE_OVERRIDE 1
#define AGES_VEHICLE_TORQUE_COMBINE_ADDITIVE 2

/* One wheel with its suspension. */
typedef struct ages_vehicle_wheel_desc {
    ages_vec3 position;                /* vehicle-local wheel centre at rest, host units */
    float radius;                      /* host units, > 0 */
    ages_vec3 suspension_axis;         /* vehicle-local unit vector toward the ground; (0,0,0) = -up */
    float width;                       /* host units */
    ages_vec3 suspension_force_offset; /* vehicle-local, host units, added to the force point */
    float mass;                        /* kg; spin inertia is 0.5 * mass * radius^2 */
    float suspension_max_raise;        /* host units of travel above rest */
    float suspension_max_drop;         /* host units of travel below rest */
    float spring_rate;                 /* N/m */
    float spring_preload;              /* N; kept for the constraint suspension (DESIGN 14), unused by force suspension */
    float damping_ratio;               /* 0..1 of critical, from spring rate and sprung mass */
    float wheel_load_ratio;            /* 0..1: tyre load from spring force (1) vs resting load (0) */
    float rollbar_scaling;             /* 0..1, anti-roll between the two wheels of an axle */
    uint32_t suspension_smoothing;     /* 0..10 steps of length averaging for visuals */
    float cornering_stiffness;         /* N/rad of slip angle; used when lateral_slip_graph is not set */
    float friction_multiplier;         /* scales surface friction to available grip */
    float side_slip_modifier;          /* scales the friction-circle clip of lateral force */
    float slip_threshold;              /* m/s of longitudinal slip that counts as slipping */
    float skid_threshold;              /* m/s of lateral speed that counts as skidding */
    float max_steer_angle;             /* degrees */
    float max_brake_torque;            /* N*m */
    float max_handbrake_torque;        /* N*m */
    float max_wheelspin_rotation;      /* rad/s; airborne wheels do not spin up past this */
    uint32_t flags;                    /* AGES_VEHICLE_WHEEL_* */
    int32_t axle;                      /* AGES_VEHICLE_AXLE_* */
    int32_t sweep_shape;               /* AGES_VEHICLE_SWEEP_* */
    int32_t external_torque_combine;   /* AGES_VEHICLE_TORQUE_COMBINE_* */
    uint32_t _pad0;
    ages_vehicle_curve lateral_slip_graph; /* x slip angle in degrees, y lateral force in N */
} ages_vehicle_wheel_desc;
AGES_ASSERT_SIZE(ages_vehicle_wheel_desc, 152);

typedef struct ages_vehicle_engine_desc {
    float max_torque;     /* N*m at the torque curve's peak */
    float max_rpm;
    float idle_rpm;
    float brake_effect;   /* N*m of engine braking per RPM with the throttle released */
    float rev_up_moi;     /* kg*m^2; how fast the engine revs up out of gear */
    float rev_down_rate;  /* RPM/s; how fast it revs down out of gear */
    ages_vehicle_curve torque_curve; /* x RPM, y torque in any scale (normalised by its peak); not set = no engine */
} ages_vehicle_engine_desc;
AGES_ASSERT_SIZE(ages_vehicle_engine_desc, 40);

/* ages_vehicle_transmission_desc.type */
#define AGES_VEHICLE_TRANSMISSION_MANUAL    0
#define AGES_VEHICLE_TRANSMISSION_AUTOMATIC 1

/* ages_vehicle_transmission_desc.flags */
#define AGES_VEHICLE_TRANSMISSION_AUTO_REVERSE 1u /* brake at a standstill selects reverse */

typedef struct ages_vehicle_transmission_desc {
    int32_t type;                 /* AGES_VEHICLE_TRANSMISSION_* */
    uint32_t flags;               /* AGES_VEHICLE_TRANSMISSION_* bits */
    uint32_t forward_gear_count;  /* 1..AGES_VEHICLE_MAX_FORWARD_GEARS */
    uint32_t reverse_gear_count;  /* 0..AGES_VEHICLE_MAX_REVERSE_GEARS */
    float forward_ratios[16];     /* gear 1 first; positive */
    float reverse_ratios[4];      /* positive; the library applies the sign */
    float final_drive_ratio;
    float change_up_rpm;          /* automatic: shift up above this */
    float change_down_rpm;        /* automatic: shift down below this */
    float gear_change_time;       /* s spent in neutral per shift */
    float efficiency;             /* 0..1 of engine torque reaching the wheels */
} ages_vehicle_transmission_desc;
AGES_ASSERT_SIZE(ages_vehicle_transmission_desc, 116);

/* ages_vehicle_steering_desc.type */
#define AGES_VEHICLE_STEER_SINGLE_ANGLE 0 /* every steered wheel turns by the same angle */
#define AGES_VEHICLE_STEER_ANGLE_RATIO  1 /* the inside wheel turns by angle_ratio of the outside one */
#define AGES_VEHICLE_STEER_ACKERMANN    2 /* Ackermann geometry from track width and wheelbase */

typedef struct ages_vehicle_steering_desc {
    int32_t type;          /* AGES_VEHICLE_STEER_* */
    float angle_ratio;     /* 0..1, AGES_VEHICLE_STEER_ANGLE_RATIO only */
    ages_vehicle_curve speed_curve; /* x forward speed in m/s, y steering scale 0..1; not set = 1 */
} ages_vehicle_steering_desc;
AGES_ASSERT_SIZE(ages_vehicle_steering_desc, 24);

/* ages_vehicle_aerofoil_desc.type: which control input deflects it. */
#define AGES_VEHICLE_AEROFOIL_FIXED    0
#define AGES_VEHICLE_AEROFOIL_WING     1 /* roll, opposite on each side */
#define AGES_VEHICLE_AEROFOIL_RUDDER   2 /* yaw */
#define AGES_VEHICLE_AEROFOIL_ELEVATOR 3 /* pitch */

typedef struct ages_vehicle_aerofoil_desc {
    ages_vec3 offset;         /* vehicle-local, host units */
    float area;               /* m^2 */
    ages_vec3 up_axis;        /* vehicle-local unit lift direction */
    float camber;             /* degrees */
    int32_t type;             /* AGES_VEHICLE_AEROFOIL_* */
    float max_control_angle;  /* degrees */
    float stall_angle;        /* degrees */
    float lift_multiplier;
    float drag_multiplier;
} ages_vehicle_aerofoil_desc;
AGES_ASSERT_SIZE(ages_vehicle_aerofoil_desc, 52);

/* ages_vehicle_thruster_desc.type: which control input steers it. */
#define AGES_VEHICLE_THRUSTER_FIXED            0
#define AGES_VEHICLE_THRUSTER_WING             1
#define AGES_VEHICLE_THRUSTER_RUDDER           2
#define AGES_VEHICLE_THRUSTER_ELEVATOR         3
#define AGES_VEHICLE_THRUSTER_HELICOPTER_ROTOR 4

typedef struct ages_vehicle_thruster_desc {
    ages_vec3 offset;         /* vehicle-local, host units, from the centre of mass */
    float max_thrust_force;   /* N at full throttle */
    ages_vec3 axis;           /* vehicle-local unit thrust direction */
    int32_t type;             /* AGES_VEHICLE_THRUSTER_* */
    float max_control_angle;  /* degrees */
} ages_vehicle_thruster_desc;
AGES_ASSERT_SIZE(ages_vehicle_thruster_desc, 36);

/* ages_vehicle_arcade_desc.flags */
#define AGES_VEHICLE_ARCADE_TORQUE_CONTROL  1u /* direct yaw/pitch/roll torque from inputs */
#define AGES_VEHICLE_ARCADE_TARGET_ROTATION 2u /* spring the chassis toward a target attitude */
#define AGES_VEHICLE_ARCADE_STABILIZE       4u /* hold altitude and horizontal position */
#define AGES_VEHICLE_ARCADE_ROLL_VS_SPEED   8u /* target-rotation roll grows with speed */

/* Arcade assists. Scalings and strengths are as in the source (DESIGN 4.3);
 * angles are degrees; they act as accelerations, so they need no unit change. */
typedef struct ages_vehicle_arcade_desc {
    uint32_t flags;                     /* AGES_VEHICLE_ARCADE_* */
    float yaw_torque_scaling;           /* torque control */
    float yaw_from_steering;
    float yaw_from_roll_torque_scaling;
    float pitch_torque_scaling;
    float roll_torque_scaling;
    float roll_from_steering;
    float torque_rotation_damping;
    float roll_control_scaling;         /* target rotation */
    float roll_max_angle;
    float pitch_control_scaling;
    float pitch_max_angle;
    float rotation_stiffness;
    float target_rotation_damping;
    float max_accel;
    float auto_centre_roll_strength;
    float auto_centre_pitch_strength;
    float auto_centre_yaw_strength;
    float altitude_hold;                /* stabilize */
    float position_hold;
} ages_vehicle_arcade_desc;
AGES_ASSERT_SIZE(ages_vehicle_arcade_desc, 80);

/* ages_vehicle_input_rate.function */
#define AGES_VEHICLE_RESPONSE_LINEAR  0
#define AGES_VEHICLE_RESPONSE_SQUARED 1
#define AGES_VEHICLE_RESPONSE_CUSTOM  2 /* uses .custom */

/* How fast a smoothed input follows the raw one, and its response curve. */
typedef struct ages_vehicle_input_rate {
    float rise_rate;          /* units of input per second, moving away from 0 */
    float fall_rate;          /* units of input per second, moving toward 0 */
    int32_t function;         /* AGES_VEHICLE_RESPONSE_* */
    uint32_t _pad0;
    ages_vehicle_curve custom; /* x |input| 0..1, y output 0..1 */
} ages_vehicle_input_rate;
AGES_ASSERT_SIZE(ages_vehicle_input_rate, 32);

/* ages_vehicle_input_desc.flags */
#define AGES_VEHICLE_DRIVE_REVERSE_AS_BRAKE  1u /* brake input reverses when stopped */
#define AGES_VEHICLE_DRIVE_THROTTLE_AS_BRAKE 2u /* throttle brakes while rolling backwards; needs DRIVE_REVERSE_AS_BRAKE */
#define AGES_VEHICLE_DRIVE_PARK_ENABLED      4u /* the parking flag holds the vehicle */

typedef struct ages_vehicle_input_desc {
    ages_vehicle_input_rate throttle;
    ages_vehicle_input_rate brake;
    ages_vehicle_input_rate steering;
    ages_vehicle_input_rate handbrake;
    ages_vehicle_input_rate pitch;
    ages_vehicle_input_rate roll;
    ages_vehicle_input_rate yaw;
    float idle_brake_input;          /* 0..1 brake applied when idle and nearly stopped */
    float stop_threshold;            /* m/s below which the vehicle counts as stopped */
    float wrong_direction_threshold; /* m/s of travel against the selected direction */
    uint32_t flags;                  /* AGES_VEHICLE_DRIVE_* */
} ages_vehicle_input_desc;
AGES_ASSERT_SIZE(ages_vehicle_input_desc, 240);

/* ages_vehicle_desc.differential */
#define AGES_VEHICLE_DIFF_UNDEFINED 0 /* drive the wheels flagged ENGINE */
#define AGES_VEHICLE_DIFF_AWD       1
#define AGES_VEHICLE_DIFF_FWD       2
#define AGES_VEHICLE_DIFF_RWD       3

/* ages_vehicle_desc.flags. Zero gives the source's default behaviour. */
#define AGES_VEHICLE_DISABLE_SUSPENSION      1u
#define AGES_VEHICLE_DISABLE_WHEEL_FRICTION  2u
#define AGES_VEHICLE_DISABLE_MECHANICAL      4u /* no engine/transmission even with a torque curve */
#define AGES_VEHICLE_DISABLE_SLEEP           8u
#define AGES_VEHICLE_LEGACY_FRICTION_POINT  16u /* apply tyre force at the wheel centre, not the contact */

typedef struct ages_vehicle_desc {
    uint32_t size; uint32_t version; /* AGES_VEHICLE_DESC_VERSION */
    uint32_t flags;                  /* AGES_VEHICLE_DISABLE_* and friends */
    uint32_t wheel_count;            /* 0..AGES_VEHICLE_MAX_WHEELS */
    uint32_t aerofoil_count;         /* 0..AGES_VEHICLE_MAX_AEROFOILS */
    uint32_t thruster_count;         /* 0..AGES_VEHICLE_MAX_THRUSTERS */
    int32_t differential;            /* AGES_VEHICLE_DIFF_* */
    float front_rear_split;          /* AWD: 0 = all front, 1 = all rear */
    float drag_coefficient;
    float downforce_coefficient;
    float drag_area;                 /* m^2 */
    float sleep_threshold;           /* m/s below which a grounded, idle vehicle may sleep */
    float sleep_slope_limit;         /* cosine of the steepest slope it may sleep on */
    uint32_t _pad0;
    const ages_vehicle_wheel_desc* wheels;              /* wheel_count, copied */
    const ages_vehicle_engine_desc* engine;             /* null = no engine */
    const ages_vehicle_transmission_desc* transmission; /* null = defaults */
    const ages_vehicle_steering_desc* steering;         /* null = defaults */
    const ages_vehicle_aerofoil_desc* aerofoils;        /* aerofoil_count, copied */
    const ages_vehicle_thruster_desc* thrusters;        /* thruster_count, copied */
    const ages_vehicle_arcade_desc* arcade;             /* null = all assists off */
    const ages_vehicle_input_desc* input;               /* null = defaults */
} ages_vehicle_desc;
#define AGES_VEHICLE_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_vehicle_desc, 120);

/* desc_defaults kinds. */
#define AGES_VEHICLE_DEFAULTS_VEHICLE      1 /* ages_vehicle_desc; pointers null, counts 0 */
#define AGES_VEHICLE_DEFAULTS_WHEEL        2 /* ages_vehicle_wheel_desc */
#define AGES_VEHICLE_DEFAULTS_ENGINE       3 /* ages_vehicle_engine_desc; curve not set */
#define AGES_VEHICLE_DEFAULTS_TRANSMISSION 4 /* ages_vehicle_transmission_desc */
#define AGES_VEHICLE_DEFAULTS_STEERING     5 /* ages_vehicle_steering_desc; curve not set */
#define AGES_VEHICLE_DEFAULTS_AEROFOIL     6 /* ages_vehicle_aerofoil_desc */
#define AGES_VEHICLE_DEFAULTS_THRUSTER     7 /* ages_vehicle_thruster_desc */
#define AGES_VEHICLE_DEFAULTS_ARCADE       8 /* ages_vehicle_arcade_desc; flags 0 */
#define AGES_VEHICLE_DEFAULTS_INPUT        9 /* ages_vehicle_input_desc */

/* ---- world -------------------------------------------------------------- */

typedef struct ages_vehicle_world_desc {
    uint32_t size; uint32_t version; /* AGES_VEHICLE_WORLD_DESC_VERSION */
    ages_space space;                /* the host's axes and units; fixed for the world's life */
    uint32_t vehicle_capacity;       /* hint, 0 = default */
    uint32_t wheel_capacity;         /* hint, 0 = default */
    uint32_t event_capacity;         /* hint, 0 = default */
    uint32_t flags;                  /* reserved, 0 */
} ages_vehicle_world_desc;
#define AGES_VEHICLE_WORLD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_vehicle_world_desc, 80);

/* ---- per-step input ----------------------------------------------------- */

/* ages_vehicle_input.flags */
#define AGES_VEHICLE_INPUT_PARKING            1u  /* hold the parking brake */
#define AGES_VEHICLE_INPUT_GEAR_UP            2u  /* one shift up (edge: set for one step) */
#define AGES_VEHICLE_INPUT_GEAR_DOWN          4u  /* one shift down (edge) */
#define AGES_VEHICLE_INPUT_SET_GEAR           8u  /* go to target_gear */
#define AGES_VEHICLE_INPUT_SET_GEAR_IMMEDIATE 16u /* with SET_GEAR: skip the change time */
#define AGES_VEHICLE_INPUT_MANUAL_GEARS       32u /* override the setup: manual this step */
#define AGES_VEHICLE_INPUT_AUTOMATIC_GEARS    64u /* override the setup: automatic this step */

/* Raw control inputs; the library smooths them with ages_vehicle_input_desc. */
typedef struct ages_vehicle_input {
    float steering;      /* -1..1, + toward right */
    float throttle;      /* 0..1 */
    float brake;         /* 0..1 */
    float handbrake;     /* 0..1 */
    float pitch;         /* -1..1 */
    float roll;          /* -1..1 */
    float yaw;           /* -1..1 */
    uint32_t flags;      /* AGES_VEHICLE_INPUT_* */
    int32_t target_gear; /* with SET_GEAR: <0 reverse, 0 neutral, >0 forward */
} ages_vehicle_input;
AGES_ASSERT_SIZE(ages_vehicle_input, 36);

/* ages_vehicle_body.flags */
#define AGES_VEHICLE_BODY_SLEEPING  1u /* the host body is asleep */
#define AGES_VEHICLE_BODY_TELEPORTED 2u /* moved discontinuously: drop velocity history */

/* The chassis rigid body at the start of the step, from the host backend. */
typedef struct ages_vehicle_body {
    ages_transform transform;   /* world pose of the vehicle frame; scale ignored */
    ages_vec3 linear_velocity;  /* world, host units/s, of the centre of mass */
    float mass;                 /* kg, > 0 */
    ages_vec3 angular_velocity; /* world, rad/s */
    uint32_t flags;             /* AGES_VEHICLE_BODY_* */
    ages_vec3 center_of_mass;   /* world position, host units */
    uint32_t _pad0;
} ages_vehicle_body;
AGES_ASSERT_SIZE(ages_vehicle_body, 96);

/* ages_vehicle_step_desc.flags */
#define AGES_VEHICLE_STEP_SERIAL 1u /* reserved: the host runs the ranges in order on one thread */

/* One fixed step. Arrays have `count` elements in the host's order; that
 * order defines the step slots the RANGE calls index. A vehicle that is not
 * listed does not step. Each vehicle may appear once. */
typedef struct ages_vehicle_step_desc {
    uint32_t size; uint32_t version; /* AGES_VEHICLE_STEP_DESC_VERSION */
    float dt;                        /* s, > 0 */
    uint32_t count;                  /* step slots */
    ages_vec3 gravity;               /* world, host units/s^2 */
    uint32_t flags;                  /* AGES_VEHICLE_STEP_* */
    const ages_vehicle_handle* vehicles;
    const ages_vehicle_input* inputs;
    const ages_vehicle_body* bodies;
} ages_vehicle_step_desc;
#define AGES_VEHICLE_STEP_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_vehicle_step_desc, 56);

/* ---- wheel traces --------------------------------------------------------- */

/* A ground trace for one wheel, in world space. radius 0 = ray, else a
 * sphere sweep. distance 0 = no trace this step (suspension disabled or the
 * vehicle is asleep): the host writes a hit with flags 0. Traces must ignore
 * the vehicle's own colliders. */
typedef struct ages_vehicle_wheel_query {
    ages_vec3 origin;     /* host units */
    float radius;         /* host units, 0 = ray */
    ages_vec3 direction;  /* unit */
    float distance;       /* host units along direction */
} ages_vehicle_wheel_query;
AGES_ASSERT_SIZE(ages_vehicle_wheel_query, 32);

/* ages_vehicle_wheel_hit.flags */
#define AGES_VEHICLE_HIT 1u

/* The host's answer to one ages_vehicle_wheel_query (first blocking hit). */
typedef struct ages_vehicle_wheel_hit {
    ages_vec3 position;   /* world contact point, host units */
    float distance;       /* host units from origin along direction (sphere: centre travel) */
    ages_vec3 normal;     /* world unit; the sweep normal for spheres, the surface normal for rays */
    float friction;       /* surface friction coefficient; 0.7 matches the source's default material */
    uint32_t flags;       /* AGES_VEHICLE_HIT when something was hit */
    uint32_t surface;     /* host surface id, copied to the wheel state */
} ages_vehicle_wheel_hit;
AGES_ASSERT_SIZE(ages_vehicle_wheel_hit, 40);

/* ---- outputs ------------------------------------------------------------ */

/* ages_vehicle_body_force.flags */
#define AGES_VEHICLE_FORCE_ASLEEP 1u /* the vehicle sleeps; forces are zero; the host may sleep the body */
#define AGES_VEHICLE_FORCE_WAKE   2u /* the vehicle woke this step; the host should wake the body */

/* What the host applies to the chassis for this step. */
typedef struct ages_vehicle_body_force {
    ages_vec3 force;                /* world, at the centre of mass (apply as a force) */
    uint32_t flags;                 /* AGES_VEHICLE_FORCE_* */
    ages_vec3 torque;               /* world, about the centre of mass */
    float _pad0;
    ages_vec3 angular_acceleration; /* world rad/s^2, applied ignoring inertia (apply as an acceleration) */
    float _pad1;
} ages_vehicle_body_force;
AGES_ASSERT_SIZE(ages_vehicle_body_force, 48);

/* ages_vehicle_wheel_state.flags */
#define AGES_VEHICLE_WHEEL_STATE_IN_CONTACT     1u
#define AGES_VEHICLE_WHEEL_STATE_SLIPPING       2u
#define AGES_VEHICLE_WHEEL_STATE_SKIDDING       4u
#define AGES_VEHICLE_WHEEL_STATE_ABS_ACTIVE     8u
#define AGES_VEHICLE_WHEEL_STATE_LOCKED        16u
#define AGES_VEHICLE_WHEEL_STATE_ENGINE_BRAKING 32u

typedef struct ages_vehicle_wheel_state {
    ages_transform local;        /* wheel visual relative to the vehicle frame: suspension, steer, spin; scale 1 */
    ages_vec3 contact_point;     /* world, host units; valid when IN_CONTACT */
    float steering_angle;        /* degrees, + toward right */
    ages_vec3 contact_force;     /* world tyre + suspension force on the chassis at this wheel */
    float angular_position;      /* rad, wrapped to [0, 2*pi) */
    ages_vec3 skid_normal;       /* world unit direction of the skid */
    float angular_velocity;      /* rad/s, + rolling forward */
    float suspension_offset;     /* host units from the rest position along -suspension_axis */
    float spring_force;          /* host force units */
    float normalized_suspension_length; /* 0 = fully raised, 1 = fully dropped */
    float slip_angle;            /* rad */
    float slip_magnitude;        /* host units/s */
    float skid_magnitude;        /* host units/s */
    float drive_torque;          /* N*m */
    float brake_torque;          /* N*m */
    float load;                  /* tyre load, host force units */
    uint32_t flags;              /* AGES_VEHICLE_WHEEL_STATE_* */
    uint32_t surface;            /* from the hit */
    uint32_t _pad0;
} ages_vehicle_wheel_state;
AGES_ASSERT_SIZE(ages_vehicle_wheel_state, 144);

/* ages_vehicle_telemetry.flags */
#define AGES_VEHICLE_TELEMETRY_IN_AIR         1u /* no wheel in contact */
#define AGES_VEHICLE_TELEMETRY_ALL_GROUNDED   2u
#define AGES_VEHICLE_TELEMETRY_ASLEEP         4u
#define AGES_VEHICLE_TELEMETRY_GEAR_CHANGING  8u
#define AGES_VEHICLE_TELEMETRY_MECHANICAL    16u /* engine and transmission simulated */

/* The caller sets size and version before vehicle_get_telemetry. */
typedef struct ages_vehicle_telemetry {
    uint32_t size; uint32_t version; /* AGES_VEHICLE_TELEMETRY_VERSION */
    int32_t gear;                    /* <0 reverse, 0 neutral, >0 forward */
    int32_t target_gear;
    float engine_rpm;
    float engine_torque;             /* N*m */
    float transmission_torque;       /* N*m */
    float forward_speed;             /* host units/s along forward */
    float forward_acceleration;      /* host units/s^2 */
    uint32_t flags;                  /* AGES_VEHICLE_TELEMETRY_* */
    ages_vec3 local_velocity;        /* host units/s as (forward, right, up) components */
    uint32_t wheel_count;
    ages_vec3 local_g_force;         /* (forward, right, up) in multiples of |gravity| */
    float steering;                  /* smoothed inputs this step */
    float throttle;
    float brake;
    float handbrake;
    float pitch;
    float roll;
    float yaw;
    uint64_t user;                   /* from vehicle_create */
} ages_vehicle_telemetry;
#define AGES_VEHICLE_TELEMETRY_VERSION 1u
AGES_ASSERT_SIZE(ages_vehicle_telemetry, 104);

#define AGES_VEHICLE_EVENT_GEAR_CHANGED        1 /* from_gear -> to_gear */
#define AGES_VEHICLE_EVENT_WHEEL_CONTACT_BEGIN 2 /* wheel, surface */
#define AGES_VEHICLE_EVENT_WHEEL_CONTACT_END   3 /* wheel, surface it left */
#define AGES_VEHICLE_EVENT_SLEEP               4
#define AGES_VEHICLE_EVENT_WAKE                5

typedef struct ages_vehicle_event {
    int32_t kind;                /* AGES_VEHICLE_EVENT_* */
    uint32_t wheel;              /* contact events */
    ages_vehicle_handle vehicle;
    int32_t from_gear;           /* GEAR_CHANGED */
    int32_t to_gear;             /* GEAR_CHANGED */
    uint32_t surface;            /* contact events: the hit's surface id */
    uint32_t _pad0;
    uint64_t user;               /* the vehicle's user value */
} ages_vehicle_event;
AGES_ASSERT_SIZE(ages_vehicle_event, 40);

/* ---- function table ----------------------------------------------------- */

typedef struct ages_vehicle_api {
    uint32_t size; uint32_t version; /* sizeof(ages_vehicle_api), AGES_VEHICLE_API_MINOR */

    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_vehicle_world_desc* desc, ages_vehicle_world* out_world);
    /* MAIN: destroys its vehicles too. */
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_vehicle_world world);
    /* READ (also safe before any world exists): fills *out with the defaults
     * for `kind` (AGES_VEHICLE_DEFAULTS_*). out_size must equal the struct's
     * size, else AGES_ERR_INVALID_ARG. */
    ages_result (AGES_CALL *desc_defaults)(ages_plugin_ctx* ctx, int32_t kind, void* out, uint32_t out_size);

    /* MAIN: copies the whole setup, curves included. The setup is part of the
     * state blob, so the host need not re-create vehicles after a hot-swap. */
    ages_result (AGES_CALL *vehicle_create)(ages_plugin_ctx* ctx, ages_vehicle_world world, const ages_vehicle_desc* desc,
                                            uint64_t user, ages_vehicle_handle* out_vehicle);
    /* MAIN */
    ages_result (AGES_CALL *vehicle_destroy)(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_handle vehicle);
    /* MAIN: live retune. With the same wheel count the dynamic state (wheel
     * spin, suspension history, engine speed, gear) carries over; otherwise
     * it resets as in vehicle_reset. */
    ages_result (AGES_CALL *vehicle_set_desc)(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_handle vehicle,
                                              const ages_vehicle_desc* desc);
    /* MAIN: clears the dynamic state (respawn): wheels stopped, suspension at
     * rest, engine at idle, first gear or neutral, smoothed inputs 0, awake. */
    ages_result (AGES_CALL *vehicle_reset)(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_handle vehicle);
    /* MAIN: external drive and brake torques (N*m) per wheel, combined by each
     * wheel's external_torque_combine. They persist until set again; either
     * array may be null for zeros. count must equal the wheel count. */
    ages_result (AGES_CALL *vehicle_set_wheel_torques)(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_handle vehicle,
                                                       const float* drive_torques, const float* brake_torques, uint32_t count);

    /* MAIN: starts a step. Copies inputs and body states, and lays the step's
     * wheels out in slot order: slot i owns wheels [out_first_wheel[i],
     * out_first_wheel[i] + wheel count of slot i). out_first_wheel has
     * step->count elements (may be null); *out_wheel_total is the size of the
     * query, hit and wheel-state arrays below. AGES_ERR_INVALID_HANDLE if a
     * vehicle is stale; AGES_ERR_INVALID_ARG if one is listed twice. */
    ages_result (AGES_CALL *step_begin)(ages_plugin_ctx* ctx, ages_vehicle_world world, const ages_vehicle_step_desc* step,
                                        uint32_t* out_first_wheel, uint32_t* out_wheel_total);
    /* RANGE: for slots [begin, end) writes their wheel traces at their global
     * wheel indices of `queries` (ages_vehicle_wheel_query, count >= wheel total). */
    ages_result (AGES_CALL *wheel_queries_range)(ages_plugin_ctx* ctx, ages_vehicle_world world, uint32_t begin, uint32_t end,
                                                 const ages_view* queries);
    /* RANGE: for slots [begin, end) reads their hits (ages_vehicle_wheel_hit at
     * global wheel indices) and runs the vehicle step. Writes one
     * ages_vehicle_body_force per slot at element i of `forces` and the wheel
     * states at global wheel indices of `wheels` (may have a null data pointer
     * to skip). Needs wheel_queries_range for the same slots first. */
    ages_result (AGES_CALL *simulate_range)(ages_plugin_ctx* ctx, ages_vehicle_world world, uint32_t begin, uint32_t end,
                                            const ages_cview* hits, const ages_view* forces, const ages_view* wheels);
    /* MAIN: ends the step: queues events, updates sleep. AGES_ERR_STATE if a
     * slot was not simulated. */
    ages_result (AGES_CALL *step_end)(ages_plugin_ctx* ctx, ages_vehicle_world world);

    /* READ: valid after the first step_end; before it, rest values. */
    ages_result (AGES_CALL *vehicle_get_telemetry)(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_handle vehicle,
                                                   ages_vehicle_telemetry* out_telemetry);
    /* READ: the wheel states from the vehicle's last step. capacity < wheel
     * count: AGES_ERR_BUFFER_TOO_SMALL, *out_count = wheel count. */
    ages_result (AGES_CALL *vehicle_get_wheels)(ages_plugin_ctx* ctx, ages_vehicle_world world, ages_vehicle_handle vehicle,
                                                ages_vehicle_wheel_state* out_wheels, uint32_t capacity, uint32_t* out_count);
    /* MAIN: moves up to `capacity` oldest events to `out_events`; call again
     * until *out_count < capacity. */
    ages_result (AGES_CALL *events_drain)(ages_plugin_ctx* ctx, ages_vehicle_world world,
                                          ages_vehicle_event* out_events, uint32_t capacity, uint32_t* out_count);
} ages_vehicle_api;
AGES_ASSERT_SIZE(ages_vehicle_api, 8 + 15 * 8);

AGES_END_C

#endif /* AGES_VEHICLE_H */
