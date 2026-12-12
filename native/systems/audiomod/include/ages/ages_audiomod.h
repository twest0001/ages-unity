/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_audiomod.h - audio modulation, analysis and gameplay audio: the public C
 * API of the "audiomod" system library (docs/systems/audiomod/DESIGN.md).
 *
 *   modulation  parameters, curves, control buses, bus mixes, generators (LFO,
 *               AD envelope, follower) and patches, evaluated at control rate
 *   zones       audio volumes with priorities: volume, low-pass, reverb, send
 *   ambience    layered one-shot/loop scheduling around a listener
 *   motors      a vehicle motor sound simulation (RPM, gear, volume, pitch)
 *   tables      wave table playback
 *   analysis    meter, loudness, LKFS, spectrum, pitch, onsets
 *
 * Engine-neutral. The library plays nothing: it computes values and emits
 * commands; the host owns sounds, mixers, traces and files.
 *
 * Units. Values in bank data are physical (seconds, Hz, dB, metres, radians)
 * except where "normalised" is said. Positions passed in calls are in host
 * units and converted with ages_space.meters_per_unit; axes come from
 * ages_space. Audio is 32-bit float, interleaved.
 *
 * Threading (ARCHITECTURE section 4).
 *   MAIN         never concurrent with another MAIN or MAIN-FENCED call.
 *   MAIN-FENCED  as MAIN, and no AUDIO call on the named object may be in
 *                flight. state_save and state_load are MAIN-FENCED for the
 *                whole context.
 *   READ         concurrent with READ, RANGE and AUDIO calls.
 *   RANGE        job-safe over a disjoint index range.
 *   AUDIO        real-time threads: no allocation, lock, system call or host
 *                callback. Safe against MAIN calls on other objects.
 *
 * Ids. Banks, buses, mixes, patches, generators, zones, palettes, layers and
 * tables use host-chosen non-zero 32-bit ids. Worlds, motors and analyzers are
 * 64-bit handles that survive a hot swap.
 *
 * Contract status: written, not yet compiled.
 */
#ifndef AGES_AUDIOMOD_H
#define AGES_AUDIOMOD_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_AM_API_MAJOR 1u
#define AGES_AM_API_MINOR 0u
#define AGES_AM_STATE_SCHEMA 1u

/* ---- limits (query keys "max_*" report them) ------------------------------ */
#define AGES_AM_MAX_BANKS 64u
#define AGES_AM_MAX_WORLDS 16u
#define AGES_AM_MAX_PARAMETERS 256u      /* per bank */
#define AGES_AM_MAX_BUSES 512u           /* per bank */
#define AGES_AM_MAX_MIXES 256u           /* per bank */
#define AGES_AM_MAX_STAGES_PER_MIX 64u
#define AGES_AM_MAX_PATCHES 512u         /* per bank */
#define AGES_AM_MAX_PATCH_INPUTS 8u
#define AGES_AM_MAX_GENERATORS 256u      /* per bank */
#define AGES_AM_MAX_CURVE_KEYS 65536u    /* per bank or motor */
#define AGES_AM_MAX_ZONES 1024u          /* per world */
#define AGES_AM_MAX_ZONE_PLANES 32u
#define AGES_AM_MAX_INSIDE_IDS 8u        /* reported in ages_am_listener_state */
#define AGES_AM_MAX_PALETTES 64u         /* active per world */
#define AGES_AM_MAX_LAYERS 256u          /* per bank */
#define AGES_AM_MAX_VOICES 256u          /* ambience voices per world */
#define AGES_AM_MAX_POINTS 65536u        /* ambience points per world */
#define AGES_AM_MAX_MOTORS 1024u
#define AGES_AM_MAX_MOTOR_COMPONENTS 16u
#define AGES_AM_MAX_GEARS 16u
#define AGES_AM_MAX_TABLES 256u
#define AGES_AM_MAX_TABLE_SAMPLES 1048576u
#define AGES_AM_MAX_ANALYZERS 128u
#define AGES_AM_MAX_CHANNELS 8u
#define AGES_AM_MIN_FFT 64u
#define AGES_AM_MAX_FFT 16384u           /* a power of two */
#define AGES_AM_MAX_BANDS 1024u

#define AGES_AM_ALL 0xFFFFFFFFu          /* "every mix" / "every palette" */

AGES_DEFINE_HANDLE(ages_am_world);
AGES_DEFINE_HANDLE(ages_am_motor);
AGES_DEFINE_HANDLE(ages_am_analyzer);

/* ======================================================================== */
/* Modulation bank                                                          */
/* ======================================================================== */

/* Parameter kinds. Mix(a, b) and the normalised -> unit conversion of each are
 * in DESIGN section 2.1. */
#define AGES_AM_PARAM_PLAIN    0
#define AGES_AM_PARAM_SCALED   1
#define AGES_AM_PARAM_VOLUME   2  /* unit = dB; unit_min is the floor (e.g. -100), unit_max the limit */
#define AGES_AM_PARAM_BIPOLAR  3  /* range = unit_max - unit_min */
#define AGES_AM_PARAM_LPF      4  /* unit = Hz */
#define AGES_AM_PARAM_HPF      5  /* unit = Hz */
#define AGES_AM_PARAM_ADDITIVE 6
#define AGES_AM_PARAM_FLAG_CLAMP 1u /* keep normalised values in [0, 1] */

typedef struct ages_am_parameter {
    uint32_t id;
    int32_t  kind;           /* AGES_AM_PARAM_* */
    uint32_t flags;          /* AGES_AM_PARAM_FLAG_* */
    float    default_value;  /* normalised */
    float    unit_min;
    float    unit_max;
} ages_am_parameter;
AGES_ASSERT_SIZE(ages_am_parameter, 24);

typedef struct ages_am_curve_key {
    float time;
    float value;
} ages_am_curve_key;
AGES_ASSERT_SIZE(ages_am_curve_key, 8);

/* Transforms of a patch input (normalised in, normalised out). */
#define AGES_AM_CURVE_LINEAR     0
#define AGES_AM_CURVE_LINEAR_INV 1
#define AGES_AM_CURVE_EXP        2
#define AGES_AM_CURVE_EXP_INV    3
#define AGES_AM_CURVE_LOG        4
#define AGES_AM_CURVE_SIN        5  /* quarter wave */
#define AGES_AM_CURVE_SIN_FULL   6
#define AGES_AM_CURVE_SCURVE     7
#define AGES_AM_CURVE_CUSTOM     8  /* piecewise linear through keys */

typedef struct ages_am_transform {
    int32_t  kind;       /* AGES_AM_CURVE_* */
    float    scalar;     /* exp/log factor, as in the source (default 2.5) */
    uint32_t first_key;  /* CUSTOM: range in ages_am_bank_desc.curve_keys */
    uint32_t key_count;
} ages_am_transform;
AGES_ASSERT_SIZE(ages_am_transform, 16);

#define AGES_AM_GEN_LFO         0
#define AGES_AM_GEN_AD_ENVELOPE 1
#define AGES_AM_GEN_FOLLOWER    2  /* peak of a meter analyzer, see follower_bind */
#define AGES_AM_GEN_FLAG_BYPASS 1u
#define AGES_AM_GEN_FLAG_LOOP   2u
#define AGES_AM_GEN_FLAG_INVERT 4u  /* follower: output 1 - level */
#define AGES_AM_LFO_SINE               0
#define AGES_AM_LFO_UP_SAW             1
#define AGES_AM_LFO_DOWN_SAW           2
#define AGES_AM_LFO_SQUARE             3
#define AGES_AM_LFO_TRIANGLE           4
#define AGES_AM_LFO_EXPONENTIAL        5
#define AGES_AM_LFO_RANDOM_SAMPLE_HOLD 6

typedef struct ages_am_generator {
    uint32_t id;
    int32_t  kind;       /* AGES_AM_GEN_* */
    uint32_t flags;      /* AGES_AM_GEN_FLAG_* */
    int32_t  shape;      /* AGES_AM_LFO_* (LFO) */
    float    frequency;  /* Hz */
    float    amplitude;
    float    offset;
    float    phase;      /* [0, 1) */
    float    pulse_width;        /* [0, 1], square */
    float    exponential_factor; /* exponential shape */
    float    attack_time;  /* s (AD envelope) */
    float    decay_time;   /* s */
    float    attack_curve;
    float    decay_curve;
    float    gain;       /* follower */
    uint32_t seed;       /* random sample and hold */
} ages_am_generator;
AGES_ASSERT_SIZE(ages_am_generator, 64);

#define AGES_AM_BUS_FLAG_BYPASS 1u

typedef struct ages_am_bus {
    uint32_t id;
    uint32_t parameter;       /* index into parameters */
    float    default_value;   /* normalised */
    uint32_t flags;           /* AGES_AM_BUS_FLAG_* */
    uint32_t first_generator; /* range in bus_generators (which holds generator indices) */
    uint32_t generator_count;
} ages_am_bus;
AGES_ASSERT_SIZE(ages_am_bus, 24);

#define AGES_AM_INPUT_FLAG_SAMPLE_AND_HOLD 1u

typedef struct ages_am_patch_input {
    uint32_t bus;    /* index into buses */
    uint32_t flags;  /* AGES_AM_INPUT_FLAG_* */
    ages_am_transform transform;
} ages_am_patch_input;
AGES_ASSERT_SIZE(ages_am_patch_input, 24);

#define AGES_AM_PATCH_FLAG_BYPASS 1u

typedef struct ages_am_patch {
    uint32_t id;
    uint32_t parameter;   /* index into parameters */
    uint32_t flags;       /* AGES_AM_PATCH_FLAG_* */
    uint32_t first_input; /* range in patch_inputs */
    uint32_t input_count; /* <= AGES_AM_MAX_PATCH_INPUTS */
    uint32_t _pad0;
} ages_am_patch;
AGES_ASSERT_SIZE(ages_am_patch, 24);

typedef struct ages_am_stage {
    uint32_t bus;          /* index into buses */
    float    value;        /* normalised target */
    float    attack_time;  /* s */
    float    release_time; /* s */
} ages_am_stage;
AGES_ASSERT_SIZE(ages_am_stage, 16);

#define AGES_AM_MIX_FLAG_RETRIGGER 1u /* re-activation restarts from the bus defaults */

typedef struct ages_am_mix {
    uint32_t id;
    uint32_t flags;       /* AGES_AM_MIX_FLAG_* */
    uint32_t first_stage; /* range in stages */
    uint32_t stage_count;
    double   duration;    /* s; < 0 = until deactivated */
} ages_am_mix;
AGES_ASSERT_SIZE(ages_am_mix, 24);

/* ---- ambience data (part of the bank) ------------------------------------- */
#define AGES_AM_LAYER_RESPAWN             0x0001u
#define AGES_AM_LAYER_DELAY_FIRST         0x0002u
#define AGES_AM_LAYER_CULL_DISTANCE       0x0004u
#define AGES_AM_LAYER_CULL_IGNORE_HEIGHT  0x0008u
#define AGES_AM_LAYER_CLAMP_HEIGHT        0x0010u
#define AGES_AM_LAYER_HEIGHT_RELATIVE     0x0020u /* clamp relative to the listener's height */
#define AGES_AM_LAYER_RANDOM_VOLUME       0x0040u
#define AGES_AM_LAYER_RANDOM_PITCH        0x0080u
#define AGES_AM_LAYER_FADE                0x0100u
#define AGES_AM_LAYER_FADE_IN_RETRIGGER_ONLY 0x0200u
#define AGES_AM_LAYER_RANDOM_SEEK         0x0400u
#define AGES_AM_LAYER_LIMIT_DURATION      0x0800u
#define AGES_AM_LAYER_ROTATE              0x1000u
#define AGES_AM_LAYER_BY_TRACE            0x2000u /* the host places the voice with a trace */
#define AGES_AM_LAYER_FILTER_POINTS       0x4000u /* spawn only near enough tagged points */

typedef struct ages_am_layer {
    uint32_t id;
    uint32_t sound_id;    /* host asset */
    uint32_t flags;       /* AGES_AM_LAYER_* */
    int32_t  max_voices;
    float sound_duration; /* s, for RANDOM_SEEK and end tracking; 0 = unknown/looping */
    float volume_base;
    float pitch_base;
    float volume_min, volume_max;
    float pitch_min, pitch_max;
    float fade_in_min, fade_in_max;       /* s */
    float fade_out_min, fade_out_max;     /* s */
    float first_delay_min, first_delay_max;
    float spawn_delay_min, spawn_delay_max;
    float distance_min, distance_max;     /* m */
    float angle_min, angle_max;           /* radians from the listener's forward, either side */
    float height_min, height_max;         /* m */
    float duration_min, duration_max;     /* s, LIMIT_DURATION */
    float azimuth_min, azimuth_max;       /* radians, ROTATE */
    float altitude_min, altitude_max;     /* radians, ROTATE */
    float trace_distance;                 /* m */
    ages_vec3 trace_vector;
    uint32_t point_tag;                   /* name id */
    uint32_t min_points;
    float point_radius;                   /* m */
} ages_am_layer;
AGES_ASSERT_SIZE(ages_am_layer, 152);

typedef struct ages_am_palette_entry {
    uint32_t layer;  /* index into layers */
    float volume;
    float pitch;
    float fade_in;   /* s, minimum on first spawn */
    float fade_out;  /* s */
} ages_am_palette_entry;
AGES_ASSERT_SIZE(ages_am_palette_entry, 20);

typedef struct ages_am_palette {
    uint32_t id;
    uint32_t first_entry;
    uint32_t entry_count;
    uint32_t _pad0;
} ages_am_palette;
AGES_ASSERT_SIZE(ages_am_palette, 16);

/* A bank is a host-owned asset: it is not in the state blob; the host registers
 * it again under the same id before state_load. All pointers may be null when
 * their count is 0. The library copies everything. */
typedef struct ages_am_bank_desc {
    uint32_t size; uint32_t version; /* sizeof, 1 */
    const ages_am_parameter*     parameters;
    const ages_am_bus*           buses;
    const uint32_t*              bus_generators;
    const ages_am_generator*     generators;
    const ages_am_patch*         patches;
    const ages_am_patch_input*   patch_inputs;
    const ages_am_mix*           mixes;
    const ages_am_stage*         stages;
    const ages_am_curve_key*     curve_keys;
    const ages_am_layer*         layers;
    const ages_am_palette_entry* palette_entries;
    const ages_am_palette*       palettes;
    uint32_t parameter_count;
    uint32_t bus_count;
    uint32_t bus_generator_count;
    uint32_t generator_count;
    uint32_t patch_count;
    uint32_t patch_input_count;
    uint32_t mix_count;
    uint32_t stage_count;
    uint32_t curve_key_count;
    uint32_t layer_count;
    uint32_t palette_entry_count;
    uint32_t palette_count;
} ages_am_bank_desc;
AGES_ASSERT_SIZE(ages_am_bank_desc, 152);

typedef struct ages_am_world_desc {
    uint32_t size; uint32_t version; /* sizeof, 1 */
    uint32_t bank_id;
    uint32_t seed;
} ages_am_world_desc;
AGES_ASSERT_SIZE(ages_am_world_desc, 16);

/* ---- value read-back ------------------------------------------------------- */
#define AGES_AM_VALUE_BUS       0u
#define AGES_AM_VALUE_PATCH     1u
#define AGES_AM_VALUE_GENERATOR 2u
#define AGES_AM_VALUE_FLAG_VALID  1u /* the id exists */
#define AGES_AM_VALUE_FLAG_BYPASS 2u

typedef struct ages_am_value_ref {
    uint32_t kind; /* AGES_AM_VALUE_* */
    uint32_t id;
} ages_am_value_ref;
AGES_ASSERT_SIZE(ages_am_value_ref, 8);

typedef struct ages_am_value {
    float normalized;
    float unit;      /* converted by the parameter; generators report normalized */
    uint32_t flags;  /* AGES_AM_VALUE_FLAG_* */
    uint32_t _pad0;
} ages_am_value;
AGES_ASSERT_SIZE(ages_am_value, 16);

/* ======================================================================== */
/* Audio zones                                                              */
/* ======================================================================== */
#define AGES_AM_ZONE_VOLUME   1u /* interior/exterior volume */
#define AGES_AM_ZONE_FILTER   2u /* interior/exterior low-pass */
#define AGES_AM_ZONE_REVERB   4u
#define AGES_AM_ZONE_SEND     8u
#define AGES_AM_ZONE_OVERRIDE 16u /* mixer override */
#define AGES_AM_ZONE_FLAG_ENABLED 1u
#define AGES_AM_SHAPE_SPHERE  0  /* radius = half_extents.x */
#define AGES_AM_SHAPE_BOX     1  /* oriented box */
#define AGES_AM_SHAPE_CAPSULE 2  /* radius = half_extents.x, half height = half_extents.y along local up */
#define AGES_AM_SHAPE_PLANES  3  /* convex: inside when dot(normal, p) <= d for every world-space plane */

typedef struct ages_am_plane {
    ages_vec3 normal;
    float d;
} ages_am_plane;
AGES_ASSERT_SIZE(ages_am_plane, 16);

typedef struct ages_am_zone {
    uint32_t size; uint32_t version; /* sizeof, 1 */
    uint32_t id;
    uint32_t flags;     /* AGES_AM_ZONE_FLAG_* */
    uint32_t payload;   /* AGES_AM_ZONE_* */
    int32_t  priority;  /* per payload kind, only the highest priority applies */
    int32_t  shape;     /* AGES_AM_SHAPE_* */
    uint32_t plane_count;
    ages_vec3 center;       /* host units */
    ages_quat rotation;
    ages_vec3 half_extents; /* host units */
    float exterior_volume, exterior_time;
    float interior_volume, interior_time;
    float exterior_lpf, exterior_lpf_time; /* Hz, s */
    float interior_lpf, interior_lpf_time;
    uint32_t reverb_id;
    float reverb_volume;
    float reverb_fade;
    uint32_t send_id;
    float send_level;
    uint32_t override_id;
    const ages_am_plane* planes; /* SHAPE_PLANES; copied */
} ages_am_zone;
AGES_ASSERT_SIZE(ages_am_zone, 136);

typedef struct ages_am_listener_state {
    uint32_t size; uint32_t version;
    uint32_t inside_count; /* zones containing the listener */
    uint32_t payload;      /* kinds with an applying zone */
    float interior_volume, exterior_volume; /* current (interpolated) values */
    float interior_lpf, exterior_lpf;
    uint32_t reverb_id;
    float reverb_volume;
    float reverb_fade;
    uint32_t send_id;
    float send_level;
    uint32_t override_id;
    uint32_t inside_ids[AGES_AM_MAX_INSIDE_IDS];
} ages_am_listener_state;
AGES_ASSERT_SIZE(ages_am_listener_state, 88);

/* Host-owned, zero-initialised, one per source; zones_sources updates it. */
typedef struct ages_am_source_state {
    float gain;   /* apply to the source */
    float lpf;    /* Hz */
    float from_gain;
    float from_lpf;
    double start_time;  /* internal: when the current interpolation began */
    uint32_t zone_hash; /* internal: the zones that contained the source */
    uint32_t flags;     /* internal */
} ages_am_source_state;
AGES_ASSERT_SIZE(ages_am_source_state, 32);

/* ======================================================================== */
/* Ambience runtime                                                         */
/* ======================================================================== */
typedef struct ages_am_listener {
    ages_vec3 position; /* host units */
    ages_vec3 forward;
    ages_vec3 up;
} ages_am_listener;
AGES_ASSERT_SIZE(ages_am_listener, 36);

#define AGES_AM_CMD_SPAWN    1
#define AGES_AM_CMD_FADE_OUT 2 /* stop voice_id over fade_time, then report voice_ended */
#define AGES_AM_CMD_FLAG_TRACE  1u /* trace from position, then call voice_moved */
#define AGES_AM_CMD_FLAG_ROTATE 2u

typedef struct ages_am_command {
    int32_t  type;   /* AGES_AM_CMD_* */
    uint32_t flags;  /* AGES_AM_CMD_FLAG_* */
    uint64_t voice_id;
    uint32_t palette_id;
    uint32_t layer_id;
    uint32_t sound_id;
    float volume;
    float pitch;
    float fade_time;      /* s */
    float start_ratio;    /* [0, 1) of the sound */
    float duration_limit; /* s; 0 = none */
    ages_vec3 position;   /* host units */
    float yaw;            /* radians */
    float pitch_angle;    /* radians */
    ages_vec3 trace_vector;
    float trace_distance; /* host units */
    float _pad0;
} ages_am_command;
AGES_ASSERT_SIZE(ages_am_command, 88);

/* ======================================================================== */
/* Motor simulation                                                         */
/* ======================================================================== */
#define AGES_AM_MOTOR_THROTTLE_STATE 0
#define AGES_AM_MOTOR_BOOST          1
#define AGES_AM_MOTOR_REVERSE        2
#define AGES_AM_MOTOR_RESISTANCE     3
#define AGES_AM_MOTOR_RPM_CURVE      4
#define AGES_AM_MOTOR_PHYSICS        5
#define AGES_AM_MOTOR_REV_LIMITER    6
#define AGES_AM_MOTOR_VELOCITY_SYNC  7

/* Indices into ages_am_motor_component.p, per kind. Speeds are m/s unless the
 * name says km/h; RPM is normalised as in the source (1 = red line). */
#define AGES_AM_P_THROTTLE_BLOWOFF_MIN_TIME 0
#define AGES_AM_P_BOOST_THROTTLE_SCALE 0
#define AGES_AM_P_BOOST_INTERP_EXP 1
#define AGES_AM_P_BOOST_INTERP_TIME 2
#define AGES_AM_P_BOOST_PITCH_INTERP_SPEED 3
#define AGES_AM_P_REVERSE_RESISTANCE_MODIFIER 0
#define AGES_AM_P_RESIST_UP_MAX_FRICTION 0
#define AGES_AM_P_RESIST_MIN_SPEED 1
#define AGES_AM_P_RPM_INTERP_SPEED 0
#define AGES_AM_P_PHYS_WEIGHT 0
#define AGES_AM_P_PHYS_ENGINE_TORQUE 1
#define AGES_AM_P_PHYS_BRAKING_POWER 2
#define AGES_AM_P_PHYS_CLUTCHED_GEAR_RATIO 3
#define AGES_AM_P_PHYS_INFINITE_GEAR_RATIO 4
#define AGES_AM_P_PHYS_UPSHIFT_MAX_RPM 5
#define AGES_AM_P_PHYS_DOWNSHIFT_START_RPM 6
#define AGES_AM_P_PHYS_CLUTCHED_FORCE 7
#define AGES_AM_P_PHYS_CLUTCHED_DECEL 8
#define AGES_AM_P_PHYS_ENGINE_GEAR_RATIO 9
#define AGES_AM_P_PHYS_ENGINE_FRICTION 10
#define AGES_AM_P_PHYS_GROUND_FRICTION 11
#define AGES_AM_P_PHYS_WIND_PER_KMH 12
#define AGES_AM_P_PHYS_RPM_INTERP_SPEED 13
#define AGES_AM_P_LIMIT_TIME 0
#define AGES_AM_P_LIMIT_AIR_MAX_THROTTLE_TIME 1
#define AGES_AM_P_LIMIT_SIDE_SPEED 2
#define AGES_AM_P_LIMIT_MAX_RPM 3
#define AGES_AM_P_LIMIT_CLUTCHED_RECOVER_RPM 4
#define AGES_AM_P_LIMIT_REVERSE_MAX_RPM 5
#define AGES_AM_P_LIMIT_REVERSE_RECOVER_RPM 6
#define AGES_AM_P_SYNC_NO_THROTTLE_TIME 0
#define AGES_AM_P_SYNC_INTERP_TIME 1
#define AGES_AM_P_SYNC_SPEED_THRESHOLD 2
#define AGES_AM_P_SYNC_INTERP_SPEED 3
#define AGES_AM_P_SYNC_FIRST_GEAR_THROTTLE 4

/* ages_am_motor_component.flags, per kind. */
#define AGES_AM_MF_ENABLED                    0x0001u
#define AGES_AM_MF_BOOST_SCALE_BY_STRENGTH    0x0002u
#define AGES_AM_MF_BOOST_MODIFY_PITCH         0x0004u
#define AGES_AM_MF_PHYS_INFINITE_GEARS        0x0008u
#define AGES_AM_MF_PHYS_DOWNSHIFT_TO_ZERO     0x0010u
#define AGES_AM_MF_LIMIT_SHIFT_TO_ZERO        0x0020u
#define AGES_AM_MF_LIMIT_ON_CLUTCH            0x0040u
#define AGES_AM_MF_LIMIT_ON_REVERSE           0x0080u
#define AGES_AM_MF_LIMIT_HOLD_RPM_IN_REVERSE  0x0100u

typedef struct ages_am_motor_component {
    int32_t  kind;       /* AGES_AM_MOTOR_* */
    uint32_t flags;      /* AGES_AM_MF_* */
    int32_t  sort_order; /* components run in ascending order */
    uint32_t first_key;  /* the component's curve in curve_keys (boost pitch, side friction, speed to RPM) */
    uint32_t key_count;
    uint32_t first_gear;
    uint32_t gear_count;
    uint32_t _pad0;
    float p[16];         /* AGES_AM_P_* */
} ages_am_motor_component;
AGES_ASSERT_SIZE(ages_am_motor_component, 96);

typedef struct ages_am_gear {
    float ratio;      /* MOTOR_PHYSICS */
    float speed_top;  /* RPM_CURVE: km/h */
    uint32_t first_key; /* RPM_CURVE: RPM over the gear's speed ratio */
    uint32_t key_count;
} ages_am_gear;
AGES_ASSERT_SIZE(ages_am_gear, 16);

typedef struct ages_am_motor_desc {
    uint32_t size; uint32_t version; /* sizeof, 1 */
    const ages_am_motor_component* components;
    const ages_am_gear* gears;
    const ages_am_curve_key* curve_keys;
    uint32_t component_count;
    uint32_t gear_count;
    uint32_t curve_key_count;
    uint32_t _pad0;
} ages_am_motor_desc;
AGES_ASSERT_SIZE(ages_am_motor_desc, 48);

#define AGES_AM_IN_DRIVING   1u
#define AGES_AM_IN_GROUNDED  2u
#define AGES_AM_IN_CAN_SHIFT 4u
#define AGES_AM_IN_CLUTCH    8u

typedef struct ages_am_motor_input {
    float speed;         /* m/s */
    float forward_speed; /* m/s, negative in reverse */
    float side_speed;    /* m/s */
    float up_speed;      /* m/s */
    float throttle;      /* [-1, 1] */
    float brake;         /* [0, 1] */
    float surface_friction;
    float motor_friction;
    float boost;
    uint32_t flags;      /* AGES_AM_IN_* */
} ages_am_motor_input;
AGES_ASSERT_SIZE(ages_am_motor_input, 40);

#define AGES_AM_EVENT_GEAR_UP           0x01u
#define AGES_AM_EVENT_GEAR_DOWN         0x02u
#define AGES_AM_EVENT_REV_LIMIT         0x04u
#define AGES_AM_EVENT_BLOWOFF           0x08u
#define AGES_AM_EVENT_THROTTLE_ENGAGED  0x10u
#define AGES_AM_EVENT_THROTTLE_RELEASED 0x20u
#define AGES_AM_EVENT_LIMITER_ON        0x40u
#define AGES_AM_EVENT_LIMITER_OFF       0x80u

typedef struct ages_am_motor_output {
    float rpm;    /* normalised */
    float volume;
    float pitch;
    float virtual_speed_kmh;
    int32_t gear;
    uint32_t events;    /* AGES_AM_EVENT_* raised by this update */
    float blowoff_time; /* s of full throttle before a BLOWOFF */
    float throttle;     /* after the components changed it */
} ages_am_motor_output;
AGES_ASSERT_SIZE(ages_am_motor_output, 32);

typedef struct ages_am_motors_packet {
    const ages_am_motor* motors;
    const ages_am_motor_input* inputs;
    ages_am_motor_output* outputs;
    float dt; /* s */
    uint32_t count;
} ages_am_motors_packet;
AGES_ASSERT_SIZE(ages_am_motors_packet, 32);

/* ======================================================================== */
/* Wave tables                                                              */
/* ======================================================================== */
#define AGES_AM_INTERP_NONE   0
#define AGES_AM_INTERP_LINEAR 1
#define AGES_AM_INTERP_CUBIC  2
#define AGES_AM_TABLE_FLAG_ONE_SHOT 1u
#define AGES_AM_TABLE_STATE_FINISHED 1u

typedef struct ages_am_table_state {
    float index;      /* next read position, in table samples */
    float last_value;
    uint32_t flags;   /* AGES_AM_TABLE_STATE_* */
    uint32_t _pad0;
} ages_am_table_state;
AGES_ASSERT_SIZE(ages_am_table_state, 16);

typedef struct ages_am_table_render {
    uint32_t size; uint32_t version; /* sizeof, 1 */
    uint32_t table_id;
    int32_t  interpolation; /* AGES_AM_INTERP_* */
    uint32_t flags;         /* AGES_AM_TABLE_FLAG_* */
    uint32_t frames;
    float frequency;        /* Hz: table cycles per second */
    float sample_rate;      /* of the output */
    float amplitude;
    float offset;
    float phase;            /* [0, 1) */
    float _pad0;
    const float* frequency_mod; /* optional, `frames` values in Hz, added to frequency */
    const float* phase_mod;     /* optional, `frames` values in cycles */
    float* out;                 /* `frames` mono samples */
    ages_am_table_state* state; /* host-owned, zero-initialised */
} ages_am_table_render;
AGES_ASSERT_SIZE(ages_am_table_render, 80);

/* ======================================================================== */
/* Analysis                                                                 */
/* ======================================================================== */
/* Result rows. A row is `stride` floats; rows are channel 0 .. n-1 and, where
 * said, one "overall" row last.
 *   METER     [level, peak, clip value, clipped samples]        + overall
 *   LOUDNESS  [energy, loudness]                                + overall
 *   LKFS      [energy, momentary, short term, integrated, gated, range low, range high]  overall only
 *   SPECTRUM  one row per band (rows = bands, stride 1)
 *   PITCH     [frequency Hz, strength]   (frequency 0 = none)
 *   ONSET     [strength, is onset 0/1]   overall only
 * ONSET live: `is onset` answers for the frame a few hops back (about 60 ms). */
#define AGES_AM_ANALYZER_METER    0
#define AGES_AM_ANALYZER_LOUDNESS 1
#define AGES_AM_ANALYZER_LKFS     2
#define AGES_AM_ANALYZER_SPECTRUM 3
#define AGES_AM_ANALYZER_PITCH    4
#define AGES_AM_ANALYZER_ONSET    5
#define AGES_AM_METER_MEAN_SQUARED 0 /* ages_am_analyzer_desc.mode, METER */
#define AGES_AM_METER_RMS          1
#define AGES_AM_METER_PEAK         2
#define AGES_AM_SCALE_LINEAR     0   /* ages_am_analyzer_desc.mode, SPECTRUM */
#define AGES_AM_SCALE_MEL        1
#define AGES_AM_SCALE_CONSTANT_Q 2
#define AGES_AM_ANALYZER_FLAG_ANALOG 1u

typedef struct ages_am_analyzer_desc {
    uint32_t size; uint32_t version; /* sizeof, 1 */
    int32_t  kind;        /* AGES_AM_ANALYZER_* */
    uint32_t channels;
    uint32_t sample_rate;
    int32_t  mode;
    uint32_t flags;       /* AGES_AM_ANALYZER_FLAG_* */
    uint32_t fft_size;    /* 0 = the kind's default */
    uint32_t hop_frames;  /* 0 = the kind's default (10 ms) */
    uint32_t bands;       /* SPECTRUM */
    float attack_ms;      /* METER */
    float release_ms;
    float peak_hold_ms;
    float clip_threshold;
    float min_hz;
    float max_hz;
    float threshold;      /* PITCH: YIN threshold; ONSET: peak picking */
    float noise_floor_db;
} ages_am_analyzer_desc;
AGES_ASSERT_SIZE(ages_am_analyzer_desc, 72);

#define AGES_AM_ANALYSIS_FLAG_VALID 1u

typedef struct ages_am_analysis_info {
    uint32_t size; uint32_t version;
    uint64_t frames;    /* input frames the result covers */
    uint32_t rows;
    uint32_t stride;    /* floats per row */
    uint32_t sequence;  /* increases with each new result */
    uint32_t flags;     /* AGES_AM_ANALYSIS_FLAG_* */
} ages_am_analysis_info;
AGES_ASSERT_SIZE(ages_am_analysis_info, 32);

typedef struct ages_am_offline_info {
    uint32_t size; uint32_t version;
    uint32_t entries;
    uint32_t rows;
    uint32_t stride;
    uint32_t _pad0;
    double entry_seconds;   /* entry i is at first_time + i * entry_seconds */
    double first_time;
    uint64_t values_needed; /* entries * rows * stride */
} ages_am_offline_info;
AGES_ASSERT_SIZE(ages_am_offline_info, 48);

/* ======================================================================== */
/* Function table                                                           */
/* ======================================================================== */
typedef struct ages_am_api {
    uint32_t size; uint32_t version; /* sizeof(ages_am_api), AGES_AM_API_MINOR */

    /* MAIN: validate and copy. Replacing a bank that a world uses keeps the
     * state of ids present in both. */
    ages_result (AGES_CALL *bank_register)(ages_plugin_ctx* ctx, uint32_t bank_id, const ages_am_bank_desc* desc);
    /* MAIN: AGES_ERR_STATE while a world uses it. */
    ages_result (AGES_CALL *bank_unregister)(ages_plugin_ctx* ctx, uint32_t bank_id);

    /* MAIN */
    ages_result (AGES_CALL *world_create)(ages_plugin_ctx* ctx, const ages_am_world_desc* desc, ages_am_world* out_world);
    /* MAIN */
    ages_result (AGES_CALL *world_destroy)(ages_plugin_ctx* ctx, ages_am_world world);
    /* MAIN: advance by dt seconds: generators, bus reset and generator mix, bus
     * mixes, patches, publish. */
    ages_result (AGES_CALL *world_update)(ages_plugin_ctx* ctx, ages_am_world world, double dt);

    /* MAIN */
    ages_result (AGES_CALL *mix_activate)(ages_plugin_ctx* ctx, ages_am_world world, uint32_t mix_id);
    /* MAIN: stages release to their bus defaults. mix_id may be AGES_AM_ALL. */
    ages_result (AGES_CALL *mix_deactivate)(ages_plugin_ctx* ctx, ages_am_world world, uint32_t mix_id);
    /* MAIN: change the targets of an active mix, fading over fade_time
     * (< 0 = each stage's own attack time). */
    ages_result (AGES_CALL *mix_set_stages)(ages_plugin_ctx* ctx, ages_am_world world, uint32_t mix_id,
                                            const ages_am_stage* stages, uint32_t count, float fade_time);
    /* MAIN: a per-bus override, as a one-stage mix owned by the world. */
    ages_result (AGES_CALL *bus_set_value)(ages_plugin_ctx* ctx, ages_am_world world, uint32_t bus_id,
                                           float value, float fade_time);
    /* MAIN */
    ages_result (AGES_CALL *bus_clear_value)(ages_plugin_ctx* ctx, ages_am_world world, uint32_t bus_id, float fade_time);
    /* MAIN: restart an LFO or envelope. */
    ages_result (AGES_CALL *generator_retrigger)(ages_plugin_ctx* ctx, ages_am_world world, uint32_t generator_id);
    /* MAIN: feed a FOLLOWER generator from a METER analyzer (id 0 unbinds). */
    ages_result (AGES_CALL *follower_bind)(ages_plugin_ctx* ctx, ages_am_world world, uint32_t generator_id,
                                           ages_am_analyzer analyzer);

    /* READ: values as of the last world_update. */
    ages_result (AGES_CALL *values_read)(ages_plugin_ctx* ctx, ages_am_world world, const ages_am_value_ref* refs,
                                         uint32_t count, ages_am_value* out_values);

    /* MAIN: add or replace the zone with zone->id. */
    ages_result (AGES_CALL *zone_set)(ages_plugin_ctx* ctx, ages_am_world world, const ages_am_zone* zone);
    /* MAIN */
    ages_result (AGES_CALL *zone_remove)(ages_plugin_ctx* ctx, ages_am_world world, uint32_t zone_id);
    /* MAIN: find the zones at the listener, resolve priorities, interpolate. */
    ages_result (AGES_CALL *listener_update)(ages_plugin_ctx* ctx, ages_am_world world, const ages_vec3* position,
                                             double dt, ages_am_listener_state* out_state);
    /* RANGE: gain and low-pass of sources [begin, end), using the listener state
     * of the last listener_update. */
    ages_result (AGES_CALL *zones_sources)(ages_plugin_ctx* ctx, ages_am_world world, const ages_vec3* positions,
                                           ages_am_source_state* states, uint32_t begin, uint32_t end);

    /* MAIN */
    ages_result (AGES_CALL *palette_start)(ages_plugin_ctx* ctx, ages_am_world world, uint32_t palette_id);
    /* MAIN: fade-out commands come with the next ambience_update. May be AGES_AM_ALL. */
    ages_result (AGES_CALL *palette_stop)(ages_plugin_ctx* ctx, ages_am_world world, uint32_t palette_id);
    /* MAIN: replace the points of one tag (host asset: set again after a swap). */
    ages_result (AGES_CALL *points_set)(ages_plugin_ctx* ctx, ages_am_world world, uint32_t tag,
                                        const ages_vec3* positions, uint32_t count);
    /* MAIN: run layer timers. *out_count commands are written; with too small a
     * capacity the rest stay queued and the result is AGES_ERR_BUFFER_TOO_SMALL. */
    ages_result (AGES_CALL *ambience_update)(ages_plugin_ctx* ctx, ages_am_world world, double dt,
                                             const ages_am_listener* listener, ages_am_command* out_commands,
                                             uint32_t capacity, uint32_t* out_count);
    /* MAIN */
    ages_result (AGES_CALL *voice_ended)(ages_plugin_ctx* ctx, ages_am_world world, uint64_t voice_id);
    /* MAIN: where a traced voice ended up (used for distance culling). */
    ages_result (AGES_CALL *voice_moved)(ages_plugin_ctx* ctx, ages_am_world world, uint64_t voice_id,
                                         const ages_vec3* position);

    /* MAIN */
    ages_result (AGES_CALL *motor_create)(ages_plugin_ctx* ctx, const ages_am_motor_desc* desc, ages_am_motor* out_motor);
    /* MAIN */
    ages_result (AGES_CALL *motor_destroy)(ages_plugin_ctx* ctx, ages_am_motor motor);
    /* MAIN */
    ages_result (AGES_CALL *motor_reset)(ages_plugin_ctx* ctx, ages_am_motor motor);
    /* RANGE: motors [begin, end) of the packet; a motor appears once per packet. */
    ages_result (AGES_CALL *motors_update)(ages_plugin_ctx* ctx, const ages_am_motors_packet* packet,
                                           uint32_t begin, uint32_t end);

    /* MAIN: copy `count` mono samples (one cycle). Replacing an id is MAIN-FENCED. */
    ages_result (AGES_CALL *table_register)(ages_plugin_ctx* ctx, uint32_t table_id, const float* samples, uint32_t count);
    /* MAIN-FENCED */
    ages_result (AGES_CALL *table_unregister)(ages_plugin_ctx* ctx, uint32_t table_id);
    /* AUDIO */
    ages_result (AGES_CALL *table_render)(ages_plugin_ctx* ctx, const ages_am_table_render* render);

    /* MAIN: all memory is allocated here. */
    ages_result (AGES_CALL *analyzer_create)(ages_plugin_ctx* ctx, const ages_am_analyzer_desc* desc,
                                             ages_am_analyzer* out_analyzer);
    /* MAIN-FENCED (this analyzer) */
    ages_result (AGES_CALL *analyzer_destroy)(ages_plugin_ctx* ctx, ages_am_analyzer analyzer);
    /* AUDIO: one producer thread per analyzer. */
    ages_result (AGES_CALL *analyzer_push)(ages_plugin_ctx* ctx, ages_am_analyzer analyzer, const float* interleaved,
                                           uint32_t frames);
    /* READ: the latest result. capacity is in floats. */
    ages_result (AGES_CALL *analyzer_read)(ages_plugin_ctx* ctx, ages_am_analyzer analyzer,
                                           ages_am_analysis_info* out_info, float* values, uint32_t capacity);
    /* MAIN: analyse a whole buffer. With values == null or too small, out_info is
     * filled and the result is AGES_ERR_BUFFER_TOO_SMALL. */
    ages_result (AGES_CALL *analyze_offline)(ages_plugin_ctx* ctx, const ages_am_analyzer_desc* desc,
                                             const float* interleaved, uint64_t frames, float* values,
                                             uint64_t capacity, ages_am_offline_info* out_info);
} ages_am_api;
AGES_ASSERT_SIZE(ages_am_api, 8 + 35 * 8);

AGES_END_C

#endif /* AGES_AUDIOMOD_H */
