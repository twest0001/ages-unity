// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/AI/MassAI/Source/MassNavigation/Private/MassAvoidanceProcessors.cpp,
//   Public/Avoidance/MassAvoidanceFragments.h, Private/MassSteeringProcessors.cpp,
//   Public/Steering/MassSteeringFragments.h,
//   Engine/Source/Runtime/AIModule/Private/Navigation/PathFollowingComponent.cpp,
//   Engine/Plugins/Runtime/NavCorridor/Source/NavCorridor/Private/NavCorridor.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Internal interface between nav/src and nav/epic: avoidance and steering. Not part
 * of the public ABI and not bound by gen_bindings.py. Plain C, no allocation, no
 * host callbacks; every function is pure over its arguments, so it is safe from
 * RANGE jobs. All positions, velocities and accelerations are host units. */
#ifndef AGES_NAV_EPIC_H
#define AGES_NAV_EPIC_H

#include "ages/ages_nav.h"

AGES_BEGIN_C

#define AGES_NAV_EPIC_MAX_COLLIDERS     6u
#define AGES_NAV_EPIC_MAX_NEIGHBOURS    32u /* candidates the caller may pass */

typedef struct ages_nav_epic_space {
    ages_vec3 up;
    ages_vec3 forward;               /* fallback direction for coincident agents */
    float meters_per_unit;
    uint32_t _pad0;
} ages_nav_epic_space;

/* ---- avoidance --------------------------------------------------------------- */
/* A navmesh boundary near the agent. `inward` points into the walkable side. */
typedef struct ages_nav_epic_edge {
    ages_vec3 start;
    ages_vec3 end;
    ages_vec3 inward;                /* unit, on the ground plane */
} ages_nav_epic_edge;

typedef struct ages_nav_epic_neighbour {
    uint64_t id;                     /* tie-break for equal distances */
    ages_vec3 position;
    ages_vec3 velocity;
    float radius;
    uint32_t can_avoid;              /* steers itself */
    uint32_t is_moving;
    uint32_t _pad0;
} ages_nav_epic_neighbour;

typedef struct ages_nav_epic_avoid_input {
    ages_vec3 position;
    ages_vec3 velocity;
    ages_vec3 steer_accel;           /* from steering; avoidance adds to it */
    float radius;
    float max_speed;
    float max_accel;
    float dt;
    float time_since_move_start;     /* seconds; large if long under way */
    float distance_to_goal;
    float desired_speed;
    uint32_t stop_at_goal;
    uint32_t edges_extruded;         /* 1: edges already allow for the radius (a navmesh boundary) */
    const ages_nav_epic_edge* edges;             /* edge_count <= AGES_NAV_MAX_WALL_EDGES */
    const ages_nav_epic_neighbour* neighbours;   /* any order; the 6 closest are used */
    uint32_t edge_count;
    uint32_t neighbour_count;
} ages_nav_epic_avoid_input;

typedef struct ages_nav_epic_avoid_output {
    ages_vec3 accel;                 /* steer_accel plus the three parts below */
    ages_vec3 wall_accel;
    ages_vec3 separation_accel;
    ages_vec3 predictive_accel;
} ages_nav_epic_avoid_output;

/* The engine's default values, converted to metres (the public
 * avoid_params_default returns these). */
void ages_nav_epic_avoid_params_default(ages_nav_avoid_params* out);
/* Clamps times and distances away from zero and scales into range. */
void ages_nav_epic_avoid_params_validate(ages_nav_avoid_params* io);
void ages_nav_epic_avoid(const ages_nav_epic_space* space, const ages_nav_avoid_params* params,
                         const ages_nav_epic_avoid_input* in, ages_nav_epic_avoid_output* out);

/* ---- steering ---------------------------------------------------------------- */
typedef struct ages_nav_epic_steer_input {
    ages_vec3 position;
    ages_vec3 velocity;              /* the previous frame's DESIRED velocity, not the measured one */
    ages_vec3 target;                /* look-ahead point from follow or corridor, or the stand point */
    ages_vec3 target_forward;        /* path direction at the target, unit */
    float distance_to_goal;
    float max_speed;
    float max_accel;
    float radius;
    float reaction_s;
    float look_ahead_s;
    uint32_t stop_at_goal;
    uint32_t standing;               /* hold position at target */
} ages_nav_epic_steer_input;

typedef struct ages_nav_epic_steer_output {
    ages_vec3 accel;
    ages_vec3 facing;                /* unit; zero = keep */
    float desired_speed;
    uint32_t halt;                   /* 1: standing and slow enough, set desired velocity to zero */
} ages_nav_epic_steer_output;

void ages_nav_epic_steer(const ages_nav_epic_space* space, const ages_nav_epic_steer_input* in,
                         ages_nav_epic_steer_output* out);

/* ---- path following rules ---------------------------------------------------- */
#define AGES_NAV_EPIC_GOAL_RADIUS_PCT   1.1f  /* agent radius added to the goal's acceptance */
#define AGES_NAV_EPIC_HALF_HEIGHT_PCT   1.05f
#define AGES_NAV_EPIC_CORNER_RADIUS_PCT 0.05f

/* 1 if within threshold + agent_radius * radius_multiplier on the ground plane and
 * within half_height * HALF_HEIGHT_PCT in height. */
uint32_t ages_nav_epic_has_reached(const ages_vec3* up, const ages_vec3* goal, const ages_vec3* position,
                                   float threshold, float agent_radius, float radius_multiplier, float half_height);
/* 1 if the agent has moved past `target` along `direction`, or stands on it. */
uint32_t ages_nav_epic_target_reached(const ages_vec3* up, const ages_vec3* target, const ages_vec3* direction,
                                      const ages_vec3* position, float threshold, float agent_radius,
                                      float half_height);
/* 1 if every sample lies within `distance` of the samples' centre. */
uint32_t ages_nav_epic_is_blocked(const ages_vec3* samples, uint32_t count, float distance);

/* ---- corridor queries -------------------------------------------------------- */
/* Portal i is path[i] with slices[i]; `count` is at least 2. */
typedef struct ages_nav_epic_corridor {
    ages_vec3 forward;               /* the host's basis: the 2D plane of the queries */
    ages_vec3 right;
    float meters_per_unit;
    uint32_t count;
    const ages_nav_path_point* path;
    const ages_nav_corridor_slice* slices;
} ages_nav_epic_corridor;

typedef struct ages_nav_epic_corridor_location {
    int32_t portal;                  /* -1: none */
    float t;                         /* along path[portal] -> path[portal + 1] */
    ages_vec3 location;              /* on the path */
} ages_nav_epic_corridor_location;

void ages_nav_epic_corridor_nearest(const ages_nav_epic_corridor* corridor, const ages_vec3* position,
                                    ages_nav_epic_corridor_location* out);
void ages_nav_epic_corridor_advance(const ages_nav_epic_corridor* corridor,
                                    const ages_nav_epic_corridor_location* from, float distance,
                                    ages_nav_epic_corridor_location* out);
/* `target` as seen from `source` through the corridor. force_look_ahead (host
 * units) searches that far instead of as far as the target; 0 = the target. */
void ages_nav_epic_corridor_visible(const ages_nav_epic_corridor* corridor,
                                    const ages_nav_epic_corridor_location* at, const ages_vec3* source,
                                    const ages_vec3* target, float force_look_ahead, ages_vec3* out);

AGES_END_C

#endif /* AGES_NAV_EPIC_H */
