/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_vfx.h - particle effects: effect assets, effect instances, spawn
 * planning and CPU particle simulation, plus the records shared byte for byte
 * with the compute and draw shaders. Public C API of the "vfx" system library
 * (docs/systems/vfx/DESIGN.md).
 *
 * Milestone 1 holds analytic emitters only: every particle is a pure function of
 * (emitter seed, particle id, age), so the library keeps no particle data. It
 * keeps a short list of spawn groups per emitter and, each step, publishes a
 * plan of draw batches. GPU batches are simulated by the engine's compute
 * kernel; CPU batches by batch_simulate.
 *
 * Conventions (ARCHITECTURE section 2):
 *   - Positions, velocities, gravity and wind are in the host's space and units.
 *     Nothing assumes an up axis: every direction is data (gravity, shape axis,
 *     cone axis, facing axis).
 *   - Emitters are local-space: shape, velocity, acceleration and point fields
 *     are relative to the instance transform. `gravity` and `wind` are in world
 *     space; the simulation rotates them into the instance's frame. Output
 *     records are in world space.
 *   - Angles are radians, time is seconds, colours are linear.
 *   - Randoms depend only on (seed, particle id, module, call).
 *
 * Threading (ARCHITECTURE section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   RANGE concurrent with other RANGE and READ calls;
 *   READ  concurrent with other RANGE and READ calls.
 *
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_VFX_H
#define AGES_VFX_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_VFX_API_MAJOR 1u
#define AGES_VFX_API_MINOR 0u
#define AGES_VFX_STATE_SCHEMA 1u

/* Limits (also answered by desc->query with the lower-case names). */
#define AGES_VFX_MAX_EFFECTS 1024u                 /* "max_effects" */
#define AGES_VFX_MAX_WORLDS 16u                    /* "max_worlds" */
#define AGES_VFX_MAX_INSTANCES 4096u               /* "max_instances", per world */
#define AGES_VFX_MAX_EMITTERS 16u                  /* per effect */
#define AGES_VFX_MAX_BURSTS 8u                     /* per emitter */
#define AGES_VFX_MAX_CURVES 64u                    /* per effect */
#define AGES_VFX_CURVE_SAMPLES 64u
#define AGES_VFX_MAX_SPAWN_GROUPS 32u              /* per emitter of an instance */
#define AGES_VFX_MAX_PARTICLES_PER_EMITTER 1048576u
#define AGES_VFX_MAX_BLOB_SIZE 1048576u
#define AGES_VFX_MAX_DELTA_TIME 60.0f
#define AGES_VFX_MIN_LOOP_DURATION 0.001f
#define AGES_VFX_MAX_PER_LOOP 1.0e9f             /* spawn_rate_max * loop_duration */
#define AGES_VFX_NO_CURVE 0xFFFFFFFFu

#define AGES_VFX_ERR_LIMIT -100                    /* a capacity above is exhausted */

AGES_DEFINE_HANDLE(ages_vfx_world);
AGES_DEFINE_HANDLE(ages_vfx_instance);

/* ---- effect asset --------------------------------------------------------- */

/* ages_vfx_emitter_desc.sim_target */
#define AGES_VFX_SIM_CPU 0u
#define AGES_VFX_SIM_GPU 1u

/* ages_vfx_emitter_desc.renderer */
#define AGES_VFX_RENDER_SPRITE 0u
#define AGES_VFX_RENDER_MESH   1u

/* ages_vfx_emitter_desc.facing (sprites) */
#define AGES_VFX_FACING_CAMERA   0u
#define AGES_VFX_FACING_VELOCITY 1u /* stretched along velocity by velocity_stretch */
#define AGES_VFX_FACING_AXIS     2u /* rotates about facing_axis toward the camera */

/* ages_vfx_shape.type; `size` per type is given beside each. */
#define AGES_VFX_SHAPE_POINT    0u /* unused */
#define AGES_VFX_SHAPE_SPHERE   1u /* x = radius */
#define AGES_VFX_SHAPE_BOX      2u /* x, y, z = half extents */
#define AGES_VFX_SHAPE_CYLINDER 3u /* x = radius, y = half height, along `axis` */
#define AGES_VFX_SHAPE_RING     4u /* x = outer radius, y = inner radius, around `axis` */

/* ages_vfx_shape.flags */
#define AGES_VFX_SHAPE_SURFACE_ONLY (1u << 0)

/* ages_vfx_emitter_desc.flags */
#define AGES_VFX_EMITTER_UNIFORM_SIZE       (1u << 0) /* one random for both sprite size axes */
#define AGES_VFX_EMITTER_UNIFORM_MESH_SCALE (1u << 1)
#define AGES_VFX_EMITTER_CONE_VELOCITY      (1u << 2)
#define AGES_VFX_EMITTER_POINT_VELOCITY     (1u << 3)
#define AGES_VFX_EMITTER_RANDOM_START_FRAME (1u << 4) /* flipbook */
#define AGES_VFX_EMITTER_UNIFORM_COLOR      (1u << 5) /* one random for all four channels */
#define AGES_VFX_EMITTER_DELAY_FIRST_LOOP   (1u << 6) /* loop_delay before the first loop only */

typedef struct ages_vfx_shape {
    uint32_t type;      /* AGES_VFX_SHAPE_* */
    uint32_t flags;     /* AGES_VFX_SHAPE_SURFACE_ONLY */
    float size[3];
    float offset[3];
    float axis[3];      /* unit; cylinder and ring */
    uint32_t _pad0;
} ages_vfx_shape;
AGES_ASSERT_SIZE(ages_vfx_shape, 48);

/* One emitter. All fields are 32-bit, so the layout is also the stride of the
 * StructuredBuffer the shaders read. min/max pairs are uniform random ranges. */
typedef struct ages_vfx_emitter_desc {
    uint32_t name_id;
    uint32_t flags;                 /* AGES_VFX_EMITTER_* */
    uint32_t sim_target;            /* AGES_VFX_SIM_* */
    uint32_t max_particles;         /* cap on slots per instance, >= 1 */
    uint32_t renderer;              /* AGES_VFX_RENDER_* */
    uint32_t material_key;          /* host-defined */
    uint32_t mesh_key;              /* host-defined; mesh renderer */
    uint32_t facing;                /* AGES_VFX_FACING_* */
    /* spawning (rate, probability and lifetime are rolled once per loop) */
    float spawn_rate_min;           /* particles per second; 0 = bursts only */
    float spawn_rate_max;
    float spawn_probability;        /* 0..1 */
    float loop_duration;            /* seconds, > 0 */
    float loop_delay;               /* before each loop */
    uint32_t loop_count;            /* 0 = forever */
    uint32_t first_burst;           /* into the blob's burst array */
    uint32_t burst_count;           /* <= AGES_VFX_MAX_BURSTS */
    /* initial values */
    float lifetime_min;
    float lifetime_max;             /* > 0 */
    float mass_min;
    float mass_max;
    float color_min[4];
    float color_max[4];
    float size_min[2];              /* sprite size, host units */
    float size_max[2];
    float rotation_min;             /* sprite roll */
    float rotation_max;
    float rotation_rate_min;        /* radians per second */
    float rotation_rate_max;
    float mesh_scale_min[3];
    float mesh_scale_max[3];
    float mesh_rotation_rate_min[3]; /* radians per second about the local axes */
    float mesh_rotation_rate_max[3];
    /* location */
    ages_vfx_shape shape;
    /* velocity */
    float velocity_min[3];
    float velocity_max[3];
    float cone_axis[3];             /* unit */
    float cone_angle;               /* half angle */
    float cone_speed_min;
    float cone_speed_max;
    float cone_falloff;             /* 0..1: slower toward the cone's edge */
    float point_origin[3];          /* AGES_VFX_EMITTER_POINT_VELOCITY: away from here */
    float point_speed_min;
    float point_speed_max;
    /* forces */
    float gravity[3];               /* world space; not divided by mass */
    float drag_min;                 /* 1/s */
    float drag_max;
    float acceleration_min[3];      /* local space force; divided by mass */
    float acceleration_max[3];
    float wind_scale;               /* of the instance's wind (world space) */
    /* over life; curve indices or AGES_VFX_NO_CURVE */
    uint32_t color_curve;           /* rgba multiplier over normalised age */
    uint32_t size_curve;            /* xy multiplier over normalised age */
    uint32_t size_speed_curve;      /* xy multiplier over speed */
    float size_speed_min;           /* speed mapped to curve position 0 */
    float size_speed_max;           /* speed mapped to curve position 1 */
    uint32_t sub_images_x;          /* flipbook grid; 1 x 1 = off */
    uint32_t sub_images_y;
    float sub_image_rate;           /* frames per second; 0 = once over the lifetime */
    float facing_axis[3];
    float velocity_stretch;         /* seconds of velocity added to the sprite length */
    /* local-space bounds for culling */
    float bounds_min[3];
    float bounds_max[3];
    float cone_inner_angle;         /* half angle of the hollow middle, 0..cone_angle */
    uint32_t mesh_scale_curve;      /* xyz multiplier over normalised age, or AGES_VFX_NO_CURVE */
    uint32_t _reserved[2];          /* 0 */
} ages_vfx_emitter_desc;
AGES_ASSERT_SIZE(ages_vfx_emitter_desc, 448);

typedef struct ages_vfx_burst {
    float time;                     /* seconds into the loop */
    uint32_t count_min;
    uint32_t count_max;
    uint32_t loop_limit;            /* fire only in the first N loops; 0 = every loop */
    float probability;              /* 0..1 */
    uint32_t _pad0;
} ages_vfx_burst;
AGES_ASSERT_SIZE(ages_vfx_burst, 24);

/* A curve: AGES_VFX_CURVE_SAMPLES rgba samples, evenly spaced over [0, 1]. */
typedef struct ages_vfx_curve {
    float rgba[256];
} ages_vfx_curve;
AGES_ASSERT_SIZE(ages_vfx_curve, 1024);

/* Effect blob (little-endian, untrusted):
 *   header, emitter_count x ages_vfx_emitter_desc at emitters_offset,
 *   burst_count x ages_vfx_burst at bursts_offset,
 *   curve_count x ages_vfx_curve at curves_offset.
 * Offsets are from the start of the blob and multiples of 16. */
#define AGES_VFX_BLOB_MAGIC AGES_FOURCC('A', 'V', 'F', 'X')
#define AGES_VFX_BLOB_VERSION 1u
typedef struct ages_vfx_effect_blob_header {
    uint32_t magic;
    uint32_t version;
    uint32_t total_size;
    uint32_t emitter_count;         /* 1..AGES_VFX_MAX_EMITTERS */
    uint32_t emitter_stride;        /* sizeof(ages_vfx_emitter_desc) */
    uint32_t burst_count;
    uint32_t curve_count;
    uint32_t content_hash;          /* writer's hash; a change restarts instances */
    uint32_t emitters_offset;
    uint32_t bursts_offset;
    uint32_t curves_offset;
    uint32_t _pad0;
} ages_vfx_effect_blob_header;
AGES_ASSERT_SIZE(ages_vfx_effect_blob_header, 48);

typedef struct ages_vfx_effect_info {
    uint32_t size; uint32_t version;
    uint32_t emitter_count;
    uint32_t burst_count;
    uint32_t curve_count;
    uint32_t content_hash;
} ages_vfx_effect_info;
#define AGES_VFX_EFFECT_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_vfx_effect_info, 24);

/* ---- worlds and instances ------------------------------------------------- */

typedef struct ages_vfx_world_desc {
    uint32_t size; uint32_t version;
    uint32_t max_instances;         /* 0 = AGES_VFX_MAX_INSTANCES */
    uint32_t _pad0;
    uint64_t user;
} ages_vfx_world_desc;
#define AGES_VFX_WORLD_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_vfx_world_desc, 24);

typedef struct ages_vfx_world_info {
    uint32_t size; uint32_t version;
    uint32_t instance_count;
    uint32_t batch_count;           /* of the last step */
    uint32_t slot_count;            /* of the last step */
    uint32_t dropped_groups;        /* spawn groups lost to the cap, since creation */
    uint64_t user;
} ages_vfx_world_info;
#define AGES_VFX_WORLD_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_vfx_world_info, 32);

typedef struct ages_vfx_instance_desc {
    uint32_t size; uint32_t version;
    uint32_t effect_id;             /* a registered effect */
    uint32_t seed;
    ages_transform transform;
    float wind[3];
    uint32_t flags;                 /* AGES_VFX_INSTANCE_* */
    float params[16];               /* 4 float4 user parameters (milestone 2) */
} ages_vfx_instance_desc;
#define AGES_VFX_INSTANCE_DESC_VERSION 1u
#define AGES_VFX_INSTANCE_PAUSED (1u << 0) /* created stopped; send PLAY */
AGES_ASSERT_SIZE(ages_vfx_instance_desc, 144);

/* ages_vfx_instance_update.mask */
#define AGES_VFX_UPDATE_TRANSFORM (1u << 0)
#define AGES_VFX_UPDATE_WIND      (1u << 1)
#define AGES_VFX_UPDATE_PARAMS    (1u << 2)

typedef struct ages_vfx_instance_update {
    ages_vfx_instance instance;
    ages_transform transform;
    float wind[3];
    uint32_t mask;
    float params[16];
} ages_vfx_instance_update;
AGES_ASSERT_SIZE(ages_vfx_instance_update, 136);

/* instance_play commands. */
#define AGES_VFX_PLAY    0u /* start or resume spawning */
#define AGES_VFX_STOP    1u /* stop spawning; live particles finish */
#define AGES_VFX_KILL    2u /* stop and remove every particle */
#define AGES_VFX_RESTART 3u /* KILL, reset time and ids, PLAY */

/* ages_vfx_instance_info.state */
#define AGES_VFX_STATE_PLAYING  0u
#define AGES_VFX_STATE_STOPPING 1u /* not spawning, particles still alive */
#define AGES_VFX_STATE_STOPPED  2u /* nothing alive: finished, killed or paused */

typedef struct ages_vfx_instance_info {
    uint32_t size; uint32_t version;
    uint32_t effect_id;
    uint32_t state;                 /* AGES_VFX_STATE_* */
    float age;                      /* seconds since play or restart */
    uint32_t slot_count;            /* of the last step */
    uint32_t group_count;
    uint32_t _pad0;
} ages_vfx_instance_info;
#define AGES_VFX_INSTANCE_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_vfx_instance_info, 32);

/* ---- the frame plan (records shared with the shaders) --------------------- */

typedef struct ages_vfx_frame_input {
    uint32_t size; uint32_t version;
    float delta_time;               /* 0..AGES_VFX_MAX_DELTA_TIME; 0 re-publishes the same particles */
    uint32_t frame_index;
} ages_vfx_frame_input;
#define AGES_VFX_FRAME_INPUT_VERSION 1u
AGES_ASSERT_SIZE(ages_vfx_frame_input, 16);

typedef struct ages_vfx_frame_stats {
    uint32_t size; uint32_t version;
    uint32_t batch_count;
    uint32_t group_count;
    uint32_t slot_count;            /* sum over batches */
    uint32_t instance_count;
    uint32_t dropped_groups;        /* this step */
    uint32_t _pad0;
} ages_vfx_frame_stats;
#define AGES_VFX_FRAME_STATS_VERSION 1u
AGES_ASSERT_SIZE(ages_vfx_frame_stats, 32);

/* A run of particle slots with consecutive ids. Slot i of the group has
 * id = id_first + i and age = age_first - i * interval. It is a particle only if
 * age >= 0, its probability roll passes and age < its rolled lifetime. The
 * library trims slots that are unborn or older than lifetime_max. */
typedef struct ages_vfx_spawn_group {
    uint32_t slot_first;            /* of the group within its batch */
    uint32_t slot_count;
    uint32_t id_first;
    float age_first;                /* seconds, of slot 0, now */
    float interval;                 /* seconds between ids; 0 for a burst */
    float probability;
    float lifetime_min;
    float lifetime_max;
} ages_vfx_spawn_group;
AGES_ASSERT_SIZE(ages_vfx_spawn_group, 32);

/* Per-batch constants; batch i uses element i. */
typedef struct ages_vfx_batch_constants {
    float rotation[4];              /* instance transform */
    float position[3];
    float delta_time;
    float scale[3];
    uint32_t seed;                  /* instance seed mixed with the emitter index */
    float wind[3];
    uint32_t group_count;
    uint32_t first_group;           /* into the step's group array */
    uint32_t slot_count;
    uint32_t effect_id;
    uint32_t emitter_index;         /* row in that effect's emitter array */
} ages_vfx_batch_constants;
AGES_ASSERT_SIZE(ages_vfx_batch_constants, 80);

/* One draw batch: the particles of one emitter of one instance. Batches are
 * ordered by (renderer, material_key, mesh_key, instance id, emitter index). */
typedef struct ages_vfx_batch {
    ages_vfx_instance instance;
    uint32_t effect_id;
    uint32_t emitter_index;
    uint32_t sim_target;
    uint32_t renderer;
    uint32_t material_key;
    uint32_t mesh_key;
    uint32_t slot_count;            /* upper bound on its particles; GPU thread count */
    uint32_t first_group;
    uint32_t group_count;
    uint32_t _pad0;
    float bounds_min[3];            /* world space */
    float bounds_max[3];
} ages_vfx_batch;
AGES_ASSERT_SIZE(ages_vfx_batch, 72);

/* One particle, written by batch_simulate or by the compute kernel. */
typedef struct ages_vfx_particle {
    float position[3];              /* world space */
    float normalized_age;
    float velocity[3];              /* world space */
    float lifetime;
    float color[4];
    float size[2];
    float rotation;                 /* sprite roll */
    float sub_image;                /* flipbook frame, fractional */
    float orientation[4];           /* mesh renderer: world-space quaternion */
    float mesh_scale[3];
    uint32_t id;
} ages_vfx_particle;
AGES_ASSERT_SIZE(ages_vfx_particle, 96);

/* ---- function table ------------------------------------------------------- */

typedef struct ages_vfx_api {
    uint32_t size; uint32_t version; /* sizeof(ages_vfx_api), AGES_VFX_API_MINOR */

    /* MAIN: validate and copy the blob (stride 1, count = bytes) under a
     * host-chosen id (non-zero). Registering an id again replaces it; its
     * instances restart if emitter_count or content_hash changed. */
    ages_result (AGES_CALL *effect_register)(ages_plugin_ctx* ctx, uint32_t effect_id, const ages_cview* blob);
    /* MAIN: AGES_ERR_STATE while instances use it. */
    ages_result (AGES_CALL *effect_unregister)(ages_plugin_ctx* ctx, uint32_t effect_id);
    /* READ */
    ages_result (AGES_CALL *effect_info)(ages_plugin_ctx* ctx, uint32_t effect_id, ages_vfx_effect_info* out_info);

    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_vfx_world_desc* desc, ages_vfx_world* out_world);
    /* MAIN: destroys its instances too. */
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_vfx_world world);
    /* READ */
    ages_result (AGES_CALL *world_info)(ages_plugin_ctx* ctx, ages_vfx_world world, ages_vfx_world_info* out_info);

    /* MAIN: AGES_ERR_NOT_FOUND if the effect is not registered. */
    ages_result (AGES_CALL *instance_create)(ages_plugin_ctx* ctx, ages_vfx_world world, const ages_vfx_instance_desc* desc,
                                             ages_vfx_instance* out_instance);
    /* MAIN */
    ages_result (AGES_CALL *instance_destroy)(ages_plugin_ctx* ctx, ages_vfx_world world, ages_vfx_instance instance);
    /* MAIN: stale handles are skipped; returns the first error. */
    ages_result (AGES_CALL *instances_update)(ages_plugin_ctx* ctx, ages_vfx_world world,
                                              const ages_vfx_instance_update* updates, uint32_t count);
    /* MAIN: command is AGES_VFX_PLAY / STOP / KILL / RESTART. */
    ages_result (AGES_CALL *instance_play)(ages_plugin_ctx* ctx, ages_vfx_world world, ages_vfx_instance instance,
                                           uint32_t command);
    /* READ */
    ages_result (AGES_CALL *instance_info)(ages_plugin_ctx* ctx, ages_vfx_world world, ages_vfx_instance instance,
                                           ages_vfx_instance_info* out_info);

    /* MAIN: advance every instance and build the plan. The plan stays valid
     * until the next MAIN call on this world. */
    ages_result (AGES_CALL *world_step)(ages_plugin_ctx* ctx, ages_vfx_world world, const ages_vfx_frame_input* input,
                                        ages_vfx_frame_stats* out_stats);
    /* READ: copy the plan. batches and constants need batch_count elements,
     * groups needs group_count; otherwise AGES_ERR_BUFFER_TOO_SMALL and nothing
     * is written. A null view pointer skips that array. */
    ages_result (AGES_CALL *world_batches)(ages_plugin_ctx* ctx, ages_vfx_world world, const ages_view* batches,
                                           const ages_view* groups, const ages_view* constants);

    /* RANGE: simulate slots [slot_begin, slot_begin + slot_count) of a batch of
     * the current plan (CPU or GPU target: the result is the same). Writes the
     * live particles of the range, packed from out_particles[0], and their number
     * to *out_written. out_particles needs capacity for slot_count records. */
    ages_result (AGES_CALL *batch_simulate)(ages_plugin_ctx* ctx, ages_vfx_world world, uint32_t batch_index,
                                            uint32_t slot_begin, uint32_t slot_count,
                                            const ages_view* out_particles, uint32_t* out_written);
} ages_vfx_api;
AGES_ASSERT_SIZE(ages_vfx_api, 120);

AGES_END_C

#endif /* AGES_VFX_H */
