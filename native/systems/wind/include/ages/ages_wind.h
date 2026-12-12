/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_wind.h - wind field, vegetation bending and procedural foliage placement.
 * Public C API of the "wind" system library (docs/systems/wind/DESIGN.md).
 *
 * The library simulates bone wind on the CPU and fills one buffer of bone
 * transforms that the engine skins with. It owns no GPU resource and no thread.
 *
 * Conventions (ARCHITECTURE section 2):
 *   - Positions and lengths without a unit suffix are in the host's space
 *     (ages_host_api.space) and host units. Nothing assumes an up axis,
 *     handedness or unit.
 *   - Physical quantities carry their unit: _mps (m/s), _pa, _kg, _m2, _s, _hz,
 *     _rad.
 *   - Quaternions are (x, y, z, w). There are no matrices.
 *
 * Threading (ARCHITECTURE section 4):
 *   MAIN   never concurrent with any other call into this system;
 *   RANGE  job-safe over a disjoint track range;
 *   READ   concurrent with other READ and RANGE calls.
 *
 * Frame:
 *   MAIN   update_begin(world, dt, &info)
 *   RANGE  simulate(world, 0 .. info.cardinal_count)               job 1
 *   RANGE  simulate(world, info.cardinal_count .. info.track_count) job 2, after job 1
 *   MAIN   update_end(world)
 *   READ   tracks / instance_bone_offsets
 *
 * Structs with `size`/`version` are extensible: the caller sets both before
 * every call, also for output structs. Version of every struct here is 1.
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_WIND_H
#define AGES_WIND_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_WIND_API_MAJOR 1u
#define AGES_WIND_API_MINOR 0u
#define AGES_WIND_STATE_SCHEMA 1u
#define AGES_WIND_STRUCT_VERSION 1u

/* ---- limits (desc->query: "max_worlds", "max_species", "max_bones", "max_instances") */
#define AGES_WIND_MAX_WORLDS 8u
#define AGES_WIND_MAX_SPECIES 256u          /* per world */
#define AGES_WIND_MAX_ASSETS 256u           /* per library */
#define AGES_WIND_MAX_BONES 1024u           /* per skeleton */
#define AGES_WIND_MAX_GROUPS 16u            /* simulation groups per species */
#define AGES_WIND_MAX_SOURCES 64u           /* per world, as are the next three */
#define AGES_WIND_MAX_FORCES 256u
#define AGES_WIND_MAX_CAPSULES 256u
#define AGES_WIND_MAX_VOLUMES 4u
#define AGES_WIND_MAX_VOLUME_DIM 64u
#define AGES_WIND_MAX_INSTANCES 1048576u    /* per world */
#define AGES_WIND_MAX_EVENTS_PER_FORCE 8u
#define AGES_WIND_MAX_HISTORY 64u           /* samples per force */
#define AGES_WIND_MAX_TRACKS_PER_SPECIES 16384u
#define AGES_WIND_DEFAULT_ACTIVE_TRACKS 256u
#define AGES_WIND_OCTANTS 8u                /* shared (cardinal) tracks per species */
#define AGES_WIND_MAX_FOLIAGE_TYPES 32u
#define AGES_WIND_CURVE_POINTS 8u

#define AGES_WIND_ERR_LIMIT -100            /* a limit above was reached */

AGES_DEFINE_HANDLE(ages_wind_world);
AGES_DEFINE_HANDLE(ages_wind_source);
AGES_DEFINE_HANDLE(ages_wind_force);
AGES_DEFINE_HANDLE(ages_wind_capsule);
AGES_DEFINE_HANDLE(ages_wind_volume);
AGES_DEFINE_HANDLE(ages_wind_species);
AGES_DEFINE_HANDLE(ages_wind_instance);

/* ---- tuning ------------------------------------------------------------- */
/* Project-wide defaults for one bone class (trunk or branch). */
typedef struct ages_wind_class_tuning {
    float base_frequency_hz;
    float tip_frequency_hz;
    float base_settling_s;
    float tip_settling_s;
    float base_max_bend_rad;           /* whole-chain budget */
    float tip_max_bend_rad;
    float tip_falloff_power;
    float wind_response_scale;
    float flutter_frequency;           /* multiplier of the sway frequency */
    float length_reference_m;
    float length_frequency_variation;  /* exponent of the length ramp; 0 = off */
    float length_frequency_min_hz;
    float length_frequency_max_hz;
    float max_settling_s;
    float stiffness_compensation;      /* 0..1 */
    float drag_coefficient;
} ages_wind_class_tuning;
AGES_ASSERT_SIZE(ages_wind_class_tuning, 64);

typedef struct ages_wind_tuning {
    uint32_t size; uint32_t version;
    ages_wind_class_tuning trunk;
    ages_wind_class_tuning branch;
    float trunk_knee_start_m;
    float trunk_knee_end_m;
    float trunk_knee_variation;
    float settling_ramp_exponent;
    float demote_grace_s;
    float demote_fade_s;
    float demote_fade_stagger;         /* below 1; branches finish earlier */
    float speed_rate_mps2;             /* slew limit on wind speed */
    float amplitude_rate_per_s;        /* slew limit on amplitude */
    float volume_speed_threshold_mps;  /* a velocity-volume cell above this promotes */
    uint32_t noise_seed;
    uint32_t _pad0;
} ages_wind_tuning;
AGES_ASSERT_SIZE(ages_wind_tuning, 184);

/* The world's global wind. */
typedef struct ages_wind_params {
    uint32_t size; uint32_t version;
    ages_vec3 direction;               /* the way the wind blows; normalised by the library */
    float speed_mps;
    float amplitude;                   /* multiplier on all applied torque */
    float min_flutter_hz;
    float max_flutter_hz;
    float flutter_ramp_start_mps;
    float flutter_ramp_end_mps;
    float flutter_frequency_scale_start;
    float flutter_frequency_scale_end;
    float flutter_amplitude_scale_start;
    float flutter_amplitude_scale_end;
    float turbulence_scale;
} ages_wind_params;
AGES_ASSERT_SIZE(ages_wind_params, 64);

/* ---- sources ------------------------------------------------------------ */
#define AGES_WIND_SOURCE_DIRECTIONAL 0u
#define AGES_WIND_SOURCE_POINT       1u
/* Sources add to the global wind: the weighted average of the sources that
 * reach a point (weights as UE), in m/s. Cardinal tracks see directional
 * sources only; point sources promote the instances they reach. */
typedef struct ages_wind_source_desc {
    uint32_t size; uint32_t version;
    uint32_t type;                     /* AGES_WIND_SOURCE_* */
    uint32_t enabled;
    ages_vec3 position;                /* point */
    ages_vec3 direction;               /* directional */
    float strength;                    /* blend weight */
    float speed_mps;
    float min_gust;
    float max_gust;
    float radius;                      /* point; host units */
    uint32_t _pad0;
} ages_wind_source_desc;
AGES_ASSERT_SIZE(ages_wind_source_desc, 64);

/* ---- force volumes ------------------------------------------------------ */
#define AGES_WIND_FORCE_RADIAL      0u
#define AGES_WIND_FORCE_DIRECTIONAL 1u /* everywhere, no falloff */
#define AGES_WIND_FORCE_SWIRL       2u
#define AGES_WIND_FORCE_CONE        3u

#define AGES_WIND_FORCE_ENABLED     (1u << 0)
#define AGES_WIND_FORCE_EVENT_ONLY  (1u << 1) /* pressure_pa applies only through events */

typedef struct ages_wind_force_desc {
    uint32_t size; uint32_t version;
    uint32_t basis;                    /* AGES_WIND_FORCE_RADIAL.. */
    uint32_t flags;
    ages_vec3 origin;
    ages_vec3 direction;               /* lobe / swirl / cone axis */
    float pressure_pa;                 /* dynamic pressure at the origin */
    float radius;
    float falloff_power;
    float lobe_amount;                 /* radial: 0 sphere .. 1 strongest directional warp */
    float half_height;                 /* extends the volume along the axis; not for cones */
    float swirl_core_radius;
    float cone_half_angle_rad;
    float turbulence_scale;
    float turbulence_rate;
    float propagation_speed_mps;
    float propagation_compression;     /* not implemented yet: no effect */
    float strength_variance;           /* 0..1 slow modulation */
    float strength_variance_hz;
    uint32_t history_samples;          /* not implemented yet: stored, no effect. Events always travel at
                                        * propagation_speed_mps; continuous strength is never delayed. */
} ages_wind_force_desc;
AGES_ASSERT_SIZE(ages_wind_force_desc, 96);

#define AGES_WIND_EVENT_FRIEDLANDER 0u /* blast: pressure then suction */
#define AGES_WIND_EVENT_PULSE       1u
#define AGES_WIND_EVENT_BURST       2u /* attack, hold, decay */

typedef struct ages_wind_event_desc {
    uint32_t size; uint32_t version;
    uint32_t type;
    float pressure_pa;
    float duration_s;                  /* Friedlander, pulse */
    float suction;                     /* Friedlander */
    float attack_s;                    /* burst */
    float hold_s;
    float decay_s;
    uint32_t _pad0;
} ages_wind_event_desc;
AGES_ASSERT_SIZE(ages_wind_event_desc, 40);

/* ---- push capsules ------------------------------------------------------ */
typedef struct ages_wind_capsule_desc {
    uint32_t size; uint32_t version;
    ages_vec3 a;
    ages_vec3 b;
    float radius;
    float strength;
    float penetration_falloff;
    uint32_t enabled;
} ages_wind_capsule_desc;
AGES_ASSERT_SIZE(ages_wind_capsule_desc, 48);

/* ---- velocity volumes ---------------------------------------------------- */
typedef struct ages_wind_volume_desc {
    uint32_t size; uint32_t version;
    ages_transform uvw_to_world;       /* [0,1]^3 -> host space: pos = corner, scale = extents */
    uint32_t dim_x;
    uint32_t dim_y;
    uint32_t dim_z;                    /* data is x + dim_x * (y + dim_y * z) */
    float velocity_to_mps;             /* multiplies the stored vectors (host axes) */
    uint32_t enabled;
    uint32_t _pad0;
} ages_wind_volume_desc;
AGES_ASSERT_SIZE(ages_wind_volume_desc, 80);

/* ---- species and instances ---------------------------------------------- */
#define AGES_WIND_GROUP_TRUNK (1u << 0) /* tapers by height, uses the trunk class */

/* Per-asset tuning of one simulation group. Negative = use the class default. */
typedef struct ages_wind_group {
    uint32_t flags;
    float base_frequency_scale;
    float tip_frequency_scale;
    float base_settling_scale;
    float tip_settling_scale;
    float base_max_bend_rad;
    float tip_max_bend_rad;
    float tip_falloff_power;
    float length_frequency_variation;
    float flutter_frequency;
    float wind_response_scale;
    float stiffness_compensation_scale;
} ages_wind_group;
AGES_ASSERT_SIZE(ages_wind_group, 48);

typedef struct ages_wind_species_desc {
    uint32_t size; uint32_t version;
    uint64_t asset_id;                 /* registered with asset_register */
    uint32_t max_active_tracks;        /* 0 = AGES_WIND_DEFAULT_ACTIVE_TRACKS */
    uint32_t min_active_tracks;        /* not implemented yet: no effect */
    uint32_t group_count;              /* the asset's group count, or 0 for class defaults (group 0 is then the trunk) */
    uint32_t flags;                    /* reserved, 0 */
    const ages_wind_group* groups;     /* copied */
} ages_wind_species_desc;
AGES_ASSERT_SIZE(ages_wind_species_desc, 40);

typedef struct ages_wind_asset_info {
    uint32_t size; uint32_t version;
    uint32_t bone_count;
    uint32_t group_count;
    float height_m;
    float bounds_radius_m;
    float mass_kg;
    float drag_area_m2;
} ages_wind_asset_info;
AGES_ASSERT_SIZE(ages_wind_asset_info, 32);

typedef struct ages_wind_world_desc {
    uint32_t size; uint32_t version;
    uint32_t max_instances;            /* 0 = AGES_WIND_MAX_INSTANCES */
    uint32_t max_species;              /* 0 = AGES_WIND_MAX_SPECIES */
    const ages_wind_tuning* tuning;    /* NULL = default_tuning */
} ages_wind_world_desc;
AGES_ASSERT_SIZE(ages_wind_world_desc, 24);

/* ---- frame output -------------------------------------------------------- */
typedef struct ages_wind_update_info {
    uint32_t size; uint32_t version;
    uint32_t cardinal_count;           /* the first cardinal_count tracks are shared ones */
    uint32_t track_count;
    uint32_t bone_count;               /* records `simulate` writes in total */
    uint32_t promoted_count;
    uint32_t fading_count;
    uint32_t dropped_promotions;       /* instances over a species' budget this frame */
    double time_s;
} ages_wind_update_info;
AGES_ASSERT_SIZE(ages_wind_update_info, 40);

/* Skinned position in instance space = rotate(rot, bind_position) + trans. */
typedef struct ages_wind_bone_xform {
    ages_quat rot;
    ages_vec3 trans;                   /* host units */
    float _pad0;
} ages_wind_bone_xform;
AGES_ASSERT_SIZE(ages_wind_bone_xform, 32);

#define AGES_WIND_TRACK_CARDINAL (1u << 0)
#define AGES_WIND_TRACK_NEW      (1u << 1) /* no previous frame: copy current to previous */
#define AGES_WIND_TRACK_FADING   (1u << 2)

typedef struct ages_wind_track {
    ages_wind_species species;
    ages_wind_instance instance;       /* null for cardinal tracks */
    uint32_t bone_offset;              /* into the bone buffer */
    uint32_t bone_count;
    uint32_t flags;
    uint32_t octant;                   /* 0 .. AGES_WIND_OCTANTS-1 */
} ages_wind_track;
AGES_ASSERT_SIZE(ages_wind_track, 32);

typedef struct ages_wind_sample {
    ages_vec3 velocity_mps;            /* global + sources + forces + volumes, host axes */
    float min_gust;
    float max_gust;
    float amplitude;
} ages_wind_sample;
AGES_ASSERT_SIZE(ages_wind_sample, 24);

/* ---- bake --------------------------------------------------------------- */
#define AGES_WIND_TRIANGLE_AUTO 0u     /* closed with volume = wood, else leaf */
#define AGES_WIND_TRIANGLE_WOOD 1u
#define AGES_WIND_TRIANGLE_LEAF 2u

/* Mesh and skeleton in the species' local space, host units and axes. */
typedef struct ages_wind_bake_input {
    uint32_t size; uint32_t version;
    const ages_vec3* positions;        /* vertex_count */
    const uint32_t* indices;           /* index_count, triangles */
    const uint16_t* vertex_bone;       /* vertex_count: dominant skin bone */
    const uint8_t* triangle_material;  /* index_count / 3, AGES_WIND_TRIANGLE_*, or NULL */
    const int32_t* bone_parent;        /* bone_count; -1 for the root; parents come first */
    const ages_transform* bone_bind;   /* bone_count, species-local */
    const uint32_t* bone_group;        /* bone_count, below group_count */
    uint32_t vertex_count;
    uint32_t index_count;
    uint32_t bone_count;
    uint32_t group_count;
    float density_kg_m3;               /* wood */
    float leaf_areal_density_kg_m2;
    float leaf_double_sided_factor;
    float self_occlusion_scale;
    float min_bone_radius_m;           /* mass floor for bones without geometry */
    float meters_per_unit;             /* of positions and bone_bind; 0 = space.meters_per_unit */
} ages_wind_bake_input;
AGES_ASSERT_SIZE(ages_wind_bake_input, 104);

/* ---- foliage ecosystem --------------------------------------------------- */
typedef struct ages_wind_curve {
    uint32_t count;                    /* 0 = the identity line y = x */
    uint32_t _pad0;
    float x[AGES_WIND_CURVE_POINTS];   /* ascending */
    float y[AGES_WIND_CURVE_POINTS];
} ages_wind_curve;
AGES_ASSERT_SIZE(ages_wind_curve, 72);

#define AGES_WIND_FOLIAGE_CAN_GROW_IN_SHADE (1u << 0)
#define AGES_WIND_FOLIAGE_SPAWNS_IN_SHADE   (1u << 1) /* needs CAN_GROW_IN_SHADE */
#define AGES_WIND_FOLIAGE_ALIGN_TO_NORMAL   (1u << 2)
#define AGES_WIND_FOLIAGE_RANDOM_YAW        (1u << 3)

typedef struct ages_wind_foliage_type {
    uint32_t size; uint32_t version;
    float collision_radius;
    float shade_radius;
    float average_spread_distance;
    float spread_variance;
    float max_initial_seed_offset;
    float initial_seed_density;        /* squared = seeds per 10 m x 10 m */
    float max_initial_age;
    float max_age;
    float overlap_priority;
    float scale_min;
    float scale_max;
    int32_t num_steps;
    int32_t seeds_per_step;
    int32_t distribution_seed;
    uint32_t flags;
    float align_max_angle_rad;         /* 0 = no limit */
    float random_pitch_rad;
    float slope_min_rad;
    float slope_max_rad;
    float height_min;                  /* along space.up */
    float height_max;
    float z_offset_min;                /* along space.up */
    float z_offset_max;
    uint32_t _pad0;
    ages_wind_curve scale_curve;       /* normalised age -> 0..1 */
    ages_wind_curve falloff_curve;     /* normalised distance -> keep probability */
} ages_wind_foliage_type;
AGES_ASSERT_SIZE(ages_wind_foliage_type, 248);

/* One square tile in the plane spanned by space.right and space.forward. */
typedef struct ages_wind_tile_desc {
    uint32_t size; uint32_t version;
    ages_vec3 origin;                  /* the corner with the smallest right/forward coordinates */
    float tile_size;
    float cell_size;                   /* broadphase cell */
    uint32_t seed;
    int32_t max_steps;                 /* below 0 = every type's num_steps */
    uint32_t max_instances;            /* guard; ERR_LIMIT beyond */
    ages_vec3 falloff_center;
    float falloff_radius;              /* 0 = no density falloff */
} ages_wind_tile_desc;
AGES_ASSERT_SIZE(ages_wind_tile_desc, 56);

#define AGES_WIND_FOLIAGE_BLOCKER (1u << 0) /* from a neighbour tile: wins overlaps, never output */

typedef struct ages_wind_foliage_instance {
    ages_vec3 position;                /* on the tile plane */
    float scale;
    ages_quat rotation;                /* yaw and pitch, before ground alignment */
    float age;
    uint32_t type;                     /* index into the types array */
    float collision_radius;            /* scaled */
    uint32_t flags;
} ages_wind_foliage_instance;
AGES_ASSERT_SIZE(ages_wind_foliage_instance, 48);

/* The host's raycast result for one instance. */
typedef struct ages_wind_ground_hit {
    ages_vec3 position;
    uint32_t hit;
    ages_vec3 normal;
    float _pad0;
} ages_wind_ground_hit;
AGES_ASSERT_SIZE(ages_wind_ground_hit, 32);

/* ---- function table ------------------------------------------------------ */
typedef struct ages_wind_api {
    uint32_t size; uint32_t version; /* sizeof(ages_wind_api), AGES_WIND_API_MINOR */

    /* READ: fill `out` (size/version set by the caller) with the defaults. */
    ages_result (AGES_CALL *default_tuning)(ages_plugin_ctx* ctx, ages_wind_tuning* out);
    ages_result (AGES_CALL *default_wind)(ages_plugin_ctx* ctx, ages_wind_params* out);
    ages_result (AGES_CALL *default_source)(ages_plugin_ctx* ctx, uint32_t type, ages_wind_source_desc* out);
    ages_result (AGES_CALL *default_force)(ages_plugin_ctx* ctx, uint32_t basis, ages_wind_force_desc* out);
    ages_result (AGES_CALL *default_event)(ages_plugin_ctx* ctx, uint32_t type, ages_wind_event_desc* out);
    ages_result (AGES_CALL *default_capsule)(ages_plugin_ctx* ctx, ages_wind_capsule_desc* out);
    ages_result (AGES_CALL *default_group)(ages_plugin_ctx* ctx, uint32_t flags, ages_wind_group* out);
    ages_result (AGES_CALL *default_foliage_type)(ages_plugin_ctx* ctx, ages_wind_foliage_type* out);
    ages_result (AGES_CALL *default_bake_input)(ages_plugin_ctx* ctx, ages_wind_bake_input* out);

    /* READ: mesh and skeleton -> skeleton asset blob. */
    ages_result (AGES_CALL *bake_skeleton)(ages_plugin_ctx* ctx, const ages_wind_bake_input* input,
                                           const ages_writer* out);
    /* MAIN: the library copies and validates the blob. Registering an id again replaces
     * it unless a species uses it (ERR_STATE). */
    ages_result (AGES_CALL *asset_register)(ages_plugin_ctx* ctx, uint64_t asset_id, const void* data, uint64_t size);
    ages_result (AGES_CALL *asset_unregister)(ages_plugin_ctx* ctx, uint64_t asset_id);
    ages_result (AGES_CALL *asset_info)(ages_plugin_ctx* ctx, uint64_t asset_id, ages_wind_asset_info* out);

    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_wind_world_desc* desc,
                                          ages_wind_world* out_world);
    /* MAIN: destroys everything the world owns. */
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_wind_world world);
    ages_result (AGES_CALL *set_tuning)(ages_plugin_ctx* ctx, ages_wind_world world, const ages_wind_tuning* tuning);
    ages_result (AGES_CALL *get_tuning)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_tuning* out);
    ages_result (AGES_CALL *set_wind)(ages_plugin_ctx* ctx, ages_wind_world world, const ages_wind_params* wind);
    ages_result (AGES_CALL *get_wind)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_params* out);

    /* MAIN */
    ages_result (AGES_CALL *source_create)(ages_plugin_ctx* ctx, ages_wind_world world,
                                           const ages_wind_source_desc* desc, ages_wind_source* out);
    ages_result (AGES_CALL *source_update)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_source source,
                                           const ages_wind_source_desc* desc);
    ages_result (AGES_CALL *source_destroy)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_source source);
    ages_result (AGES_CALL *force_create)(ages_plugin_ctx* ctx, ages_wind_world world,
                                          const ages_wind_force_desc* desc, ages_wind_force* out);
    ages_result (AGES_CALL *force_update)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_force force,
                                          const ages_wind_force_desc* desc);
    ages_result (AGES_CALL *force_destroy)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_force force);
    /* MAIN: an event starting now at the force's current origin. */
    ages_result (AGES_CALL *force_emit_event)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_force force,
                                              const ages_wind_event_desc* event);
    ages_result (AGES_CALL *capsule_create)(ages_plugin_ctx* ctx, ages_wind_world world,
                                            const ages_wind_capsule_desc* desc, ages_wind_capsule* out);
    ages_result (AGES_CALL *capsule_update)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_capsule capsule,
                                            const ages_wind_capsule_desc* desc);
    ages_result (AGES_CALL *capsule_destroy)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_capsule capsule);
    ages_result (AGES_CALL *volume_create)(ages_plugin_ctx* ctx, ages_wind_world world,
                                           const ages_wind_volume_desc* desc, ages_wind_volume* out);
    /* MAIN: replaces the descriptor and copies the grid. count must be
     * dim_x * dim_y * dim_z. Call again when the volume moves or changes. */
    ages_result (AGES_CALL *volume_set)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_volume volume,
                                        const ages_wind_volume_desc* desc, const ages_vec3* velocities,
                                        uint64_t count);
    ages_result (AGES_CALL *volume_destroy)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_volume volume);

    /* MAIN */
    ages_result (AGES_CALL *species_create)(ages_plugin_ctx* ctx, ages_wind_world world,
                                            const ages_wind_species_desc* desc, ages_wind_species* out);
    /* MAIN: retune without a rebake; bone state is kept. */
    ages_result (AGES_CALL *species_set_groups)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_species species,
                                                const ages_wind_group* groups, uint32_t group_count);
    /* MAIN: destroys its instances. */
    ages_result (AGES_CALL *species_destroy)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_species species);
    /* MAIN: transforms place instances in the world (host space). */
    ages_result (AGES_CALL *instances_create)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_species species,
                                              const ages_transform* transforms, uint32_t count,
                                              ages_wind_instance* out_instances);
    /* MAIN: stale handles are skipped; returns the first error. */
    ages_result (AGES_CALL *instances_update)(ages_plugin_ctx* ctx, ages_wind_world world,
                                              const ages_wind_instance* instances,
                                              const ages_transform* transforms, uint32_t count);
    ages_result (AGES_CALL *instances_destroy)(ages_plugin_ctx* ctx, ages_wind_world world,
                                               const ages_wind_instance* instances, uint32_t count);

    /* MAIN: advance time, choose tracks. dt is clamped to [0, 0.1]. */
    ages_result (AGES_CALL *update_begin)(ages_plugin_ctx* ctx, ages_wind_world world, float dt,
                                          ages_wind_update_info* out_info);
    /* RANGE: step tracks [first, first + count). `bones` holds ages_wind_bone_xform,
     * at least info.bone_count elements; each track writes only its own slice. */
    ages_result (AGES_CALL *simulate)(ages_plugin_ctx* ctx, ages_wind_world world, uint32_t first, uint32_t count,
                                      const ages_view* bones);
    /* MAIN: after every simulate range has finished. */
    ages_result (AGES_CALL *update_end)(ages_plugin_ctx* ctx, ages_wind_world world);

    /* READ: the current track table. `capacity` elements in out; out_count gets the
     * number required (ERR_BUFFER_TOO_SMALL if larger). */
    ages_result (AGES_CALL *tracks)(ages_plugin_ctx* ctx, ages_wind_world world, ages_wind_track* out,
                                    uint32_t capacity, uint32_t* out_count);
    /* READ: first bone of each instance's current track (its own or its octant's).
     * Stale handles get UINT32_MAX. */
    ages_result (AGES_CALL *instance_bone_offsets)(ages_plugin_ctx* ctx, ages_wind_world world,
                                                   const ages_wind_instance* instances, uint32_t* out_offsets,
                                                   uint32_t count);
    /* READ: the wind at `count` positions. */
    ages_result (AGES_CALL *sample)(ages_plugin_ctx* ctx, ages_wind_world world, const ages_vec3* positions,
                                    ages_wind_sample* out, uint32_t count);

    /* READ: run the ecosystem simulation for one tile. Deterministic. `blockers`
     * are neighbour instances (BLOCKER flag implied). out_count gets the number
     * produced; ERR_BUFFER_TOO_SMALL if it exceeds capacity. */
    ages_result (AGES_CALL *foliage_simulate)(ages_plugin_ctx* ctx, const ages_wind_foliage_type* types,
                                              uint32_t type_count, const ages_wind_tile_desc* tile,
                                              const ages_wind_foliage_instance* blockers, uint32_t blocker_count,
                                              ages_wind_foliage_instance* out, uint32_t capacity,
                                              uint32_t* out_count);
    /* READ: apply slope, height, falloff, alignment, pitch and z offset to ground
     * hits (one per instance). out_transforms and out_source hold `count` elements. */
    ages_result (AGES_CALL *foliage_place)(ages_plugin_ctx* ctx, const ages_wind_foliage_type* types,
                                           uint32_t type_count, const ages_wind_tile_desc* tile,
                                           const ages_wind_foliage_instance* instances,
                                           const ages_wind_ground_hit* hits, uint32_t count,
                                           ages_transform* out_transforms, uint32_t* out_source,
                                           uint32_t* out_count);
} ages_wind_api;

AGES_END_C

#endif /* AGES_WIND_H */
