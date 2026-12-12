/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_sky.h - physically based sky, atmosphere, height fog, volumetric fog,
 * volumetric clouds and local fog volumes. Public C API of the "sky" system
 * library (docs/systems/sky/DESIGN.md).
 *
 * The library is the CPU half only: validated parameter blocks, look-up-table
 * invalidation, light colour through the atmosphere, froxel and render-target
 * sizing, cloud shadow-map matrices, temporal history indices and local fog
 * volume packing. It owns no GPU resource. Every frame it fills one POD
 * constant block (ages_sky_gpu_constants, below) that the engine uploads as-is;
 * the engine-neutral HLSL reads the same layout through a header generated from
 * this file (scripts/gen_sky_hlsl.py).
 *
 * Conventions (ARCHITECTURE section 2):
 *   - Positions and directions are in the host's space (ages_host_api.space) and
 *     host units. The library reads space->up / forward / right wherever UE-style
 *     code assumed Z-up, X-forward; nothing assumes an engine's axes.
 *   - Medium and planet parameters carry their unit in the field name:
 *     _km, _m, _per_km, _per_m, _lux, _rad. They are physical (SI-based) values,
 *     independent of the host unit; the library scales them by
 *     space->meters_per_unit when it writes GPU constants.
 *   - Colours are linear Rec.709 / sRGB primaries.
 *   - The only matrices are float[16], column-major, column vectors (p' = M p),
 *     in the host GPU's clip convention (declared per frame by AGES_SKY_CLIP_*).
 *   - "Camera-relative" positions are world positions minus the camera position
 *     of the current frame (UE calls this translated world space).
 *
 * Threading (ARCHITECTURE section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ calls;
 *   ANY   pure function of its arguments, callable from any thread at any time.
 * There are no RANGE entry points: the per-frame CPU work is a few microseconds
 * per view, and the heavy work is on the GPU.
 *
 * Every table function takes the plugin context first and returns ages_result.
 */
#ifndef AGES_SKY_H
#define AGES_SKY_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_SKY_API_MAJOR 1u
#define AGES_SKY_API_MINOR 0u
#define AGES_SKY_STATE_SCHEMA 1u

/* Limits (also answered by desc->query with the lower-case names). */
#define AGES_SKY_MAX_SKIES 16u              /* "max_skies" */
#define AGES_SKY_MAX_VIEWS 64u              /* "max_views", per sky */
#define AGES_SKY_MAX_LIGHTS 2u              /* atmosphere lights (sun, moon) */
#define AGES_SKY_MAX_FOG_VOLUMES 4096u      /* "max_fog_volumes", per sky */
#define AGES_SKY_MAX_FOG_VOLUMES_PER_VIEW 256u
#define AGES_SKY_FOG_JITTER_COUNT 16u       /* volumetric fog history-miss jitter offsets */
/* desc->query("gpu_layout") answers sizeof(ages_sky_gpu_constants) (2624 at API 1.0);
 * a host refuses a library whose GPU layout differs from its compiled shaders. */

AGES_DEFINE_HANDLE(ages_sky);
AGES_DEFINE_HANDLE(ages_sky_view);
AGES_DEFINE_HANDLE(ages_sky_fog_volume);

typedef struct ages_sky_rgb { float r, g, b; } ages_sky_rgb;
AGES_ASSERT_SIZE(ages_sky_rgb, 12);

/* ---- quality ------------------------------------------------------------- */

/* Presets for quality_preset. DESKTOP reproduces the UE 5.9 console-variable
 * defaults exactly; the others are our own. */
#define AGES_SKY_PRESET_DESKTOP  0
#define AGES_SKY_PRESET_LOW_END  1  /* smaller LUTs and froxels, quarter-res clouds */
#define AGES_SKY_PRESET_LUT_ONLY 2  /* atmosphere + height fog only; no clouds, no froxels */
#define AGES_SKY_PRESET_CINEMATIC 3 /* full-res clouds, LUT32, high-quality multi-scattering */

/* ages_sky_quality.features: which subsystems may run at all. */
#define AGES_SKY_FEATURE_ATMOSPHERE     (1u << 0)
#define AGES_SKY_FEATURE_HEIGHT_FOG     (1u << 1)
#define AGES_SKY_FEATURE_VOLUMETRIC_FOG (1u << 2)
#define AGES_SKY_FEATURE_CLOUDS         (1u << 3)
#define AGES_SKY_FEATURE_LOCAL_FOG      (1u << 4)
#define AGES_SKY_FEATURE_CLOUD_SHADOWS  (1u << 5)
#define AGES_SKY_FEATURE_CLOUD_SKY_AO   (1u << 6)
#define AGES_SKY_FEATURE_ALL            0x7Fu

/* ages_sky_quality.atmosphere_flags */
#define AGES_SKY_ATMO_FAST_SKY_LUT          (1u << 0) /* draw the sky from the sky-view LUT (r.SkyAtmosphere.FastSkyLUT) */
#define AGES_SKY_ATMO_FAST_AP_ON_OPAQUE     (1u << 1) /* aerial perspective on opaque from the volume */
#define AGES_SKY_ATMO_MS_HIGH_QUALITY       (1u << 2) /* 64-sample multi-scattering approximation */
#define AGES_SKY_ATMO_LUT32                 (1u << 3) /* RGBA32F LUTs instead of RGBA16F */
#define AGES_SKY_ATMO_TRANSMITTANCE_SMALL   (1u << 4) /* RGBA8 transmittance LUT (sqrt-encoded) */
#define AGES_SKY_ATMO_PER_PIXEL_NOISE       (1u << 5) /* blue-noise sample offset when ray marching per pixel */
#define AGES_SKY_ATMO_SAMPLE_LIGHT_SHADOW   (1u << 6) /* sample the main light's shadow map (volumetric shadows) */
#define AGES_SKY_ATMO_DISTANT_SKY_LIGHT     (1u << 7) /* compute the distant sky light LUT (ambient on clouds and fog) */
#define AGES_SKY_ATMO_AP_DEPTH_TEST         (1u << 8) /* skip pixels closer than the aerial-perspective start depth */

/* ages_sky_quality.fog_flags */
#define AGES_SKY_VFOG_TEMPORAL_REPROJECTION (1u << 0)
#define AGES_SKY_VFOG_JITTER                (1u << 1)
#define AGES_SKY_VFOG_EMISSIVE              (1u << 2)
#define AGES_SKY_VFOG_CONSERVATIVE_DEPTH    (1u << 3)
#define AGES_SKY_VFOG_LOCAL_LIGHTS          (1u << 4) /* additional (punctual) lights scatter in the froxels */
#define AGES_SKY_VFOG_LOCAL_LIGHT_SHADOWS   (1u << 5)

/* ages_sky_quality.cloud_flags */
#define AGES_SKY_CLOUD_AERIAL_PERSPECTIVE   (1u << 0)
#define AGES_SKY_CLOUD_DISTANT_SKY_LIGHT    (1u << 1)
#define AGES_SKY_CLOUD_ATMOSPHERIC_LIGHTS   (1u << 2)
#define AGES_SKY_CLOUD_LOCAL_LIGHTS         (1u << 3) /* experimental in UE; off by default */
#define AGES_SKY_CLOUD_APPLY_FOG_LATE       (1u << 4)
#define AGES_SKY_CLOUD_APPLY_FOG_ALL_PIXELS (1u << 5)
#define AGES_SKY_CLOUD_REPROJECTION_BOX     (1u << 6) /* clamp reprojected history to the new neighbourhood */
#define AGES_SKY_CLOUD_HIGH_QUALITY_AP      (1u << 7)
#define AGES_SKY_CLOUD_SHADOW_SNAP_TO_PIXEL (1u << 8)
#define AGES_SKY_CLOUD_SKY_AO_FILTERING     (1u << 9)
#define AGES_SKY_CLOUD_EMPTY_SPACE_SKIPPING (1u << 10) /* experimental in UE; off by default */

/* ages_sky_quality.local_fog_flags */
#define AGES_SKY_LFOG_INTO_VOLUMETRIC_FOG   (1u << 0)
#define AGES_SKY_LFOG_ON_TRANSLUCENT        (1u << 1)
#define AGES_SKY_LFOG_HALF_RESOLUTION       (1u << 2)

/* Cloud render-target modes (UE r.VolumetricRenderTarget.Mode). */
#define AGES_SKY_CLOUD_RT_QUARTER_TRACE_HALF_RECONSTRUCT 0 /* default */
#define AGES_SKY_CLOUD_RT_HALF_TRACE                     1
#define AGES_SKY_CLOUD_RT_QUARTER_TRACE_FULL_RECONSTRUCT 2 /* cannot intersect opaque */
#define AGES_SKY_CLOUD_RT_FULL_TRACE                     3 /* cinematic */

/* Engine-wide knobs that UE keeps in console variables. One block per sky.
 * Every field is clamped by set_quality the way UE clamps the cvar. */
typedef struct ages_sky_quality {
    uint32_t size; uint32_t version;          /* AGES_SKY_QUALITY_VERSION */
    uint32_t features;                        /* AGES_SKY_FEATURE_* */
    uint32_t atmosphere_flags;                /* AGES_SKY_ATMO_* */
    /* Atmosphere LUTs (UE defaults in brackets). Sizes are clamped to >= 4. */
    uint32_t transmittance_lut_width;         /* [256] */
    uint32_t transmittance_lut_height;        /* [64] */
    uint32_t multi_scattering_lut_width;      /* [32] */
    uint32_t multi_scattering_lut_height;     /* [32] */
    uint32_t sky_view_lut_width;              /* [192] */
    uint32_t sky_view_lut_height;             /* [104] */
    uint32_t ap_volume_width;                 /* [32] screen-space width = height */
    uint32_t ap_volume_depth_slices;          /* [16] */
    float    ap_volume_depth_km;              /* [96] >= 1 */
    float    ap_sample_count_max_per_slice;   /* [2] */
    float    sample_count_min;                /* [2] >= 1 */
    float    sample_count_max;                /* [32] >= min */
    float    distance_to_sample_count_max_km; /* [150] */
    float    fast_sky_sample_count_min;       /* [4] */
    float    fast_sky_sample_count_max;       /* [32] */
    float    fast_sky_distance_to_sample_count_max_km; /* [150] */
    float    transmittance_lut_sample_count;  /* [10] */
    float    multi_scattering_lut_sample_count; /* [15] */
    float    distant_sky_light_altitude_km;   /* [6] */
    /* Volumetric fog (froxels). */
    uint32_t fog_flags;                       /* AGES_SKY_VFOG_* [TEMPORAL|JITTER|EMISSIVE|CONSERVATIVE_DEPTH|LOCAL_LIGHTS|LOCAL_LIGHT_SHADOWS] */
    uint32_t fog_grid_pixel_size;             /* [16] >= 1 */
    uint32_t fog_grid_size_z;                 /* [64] >= 1 */
    float    fog_depth_distribution_scale;    /* [32] */
    float    fog_history_weight;              /* [0.9] */
    uint32_t fog_history_miss_supersample_count; /* [4] rounded to 1, 4, 8 or 16 */
    float    fog_inverse_squared_light_distance_bias_scale; /* [1] */
    float    fog_light_soft_fading;           /* [0] */
    float    fog_grid_center_offset_from_depth_buffer; /* [0.5] */
    float    fog_offset_threshold_to_accept_depth_buffer_offset; /* [1] */
    /* Volumetric clouds. */
    uint32_t cloud_flags;                     /* AGES_SKY_CLOUD_* */
    uint32_t cloud_rt_mode;                   /* AGES_SKY_CLOUD_RT_* [0] */
    uint32_t cloud_upsampling_mode;           /* [4] 0 bilinear .. 4 bilateral; forced to 2 by RT modes 2 and 3 */
    uint32_t cloud_sample_min_count;          /* [2] */
    uint32_t cloud_sample_clamp_count;        /* [2147483647] */
    uint32_t cloud_step_size_on_zero_conservative_density; /* [1] */
    float    cloud_distance_to_sample_max_count_km; /* [15] */
    float    cloud_view_ray_sample_max_count; /* [768] */
    float    cloud_reflection_ray_sample_max_count; /* [80] */
    float    cloud_shadow_view_ray_sample_max_count; /* [80] */
    float    cloud_shadow_reflection_ray_sample_max_count; /* [24] */
    uint32_t cloud_shadow_map_max_resolution; /* [2048] */
    float    cloud_shadow_map_snap_length_km; /* [20] */
    float    cloud_shadow_map_ray_sample_max_count; /* [128] */
    float    cloud_shadow_map_ray_sample_horizon_multiplier; /* [2] */
    float    cloud_shadow_map_light_distance_override_km; /* [0] = derived from extent */
    uint32_t cloud_shadow_map_spatial_filtering; /* [1] blur iterations, <= 4 */
    float    cloud_shadow_temporal_new_frame_weight; /* [1] = temporal filtering off */
    float    cloud_shadow_temporal_cut_history_rad;  /* [10 deg] light rotation that restarts history */
    uint32_t cloud_sky_ao_max_resolution;     /* [2048] */
    float    cloud_sky_ao_snap_length_km;     /* [20] */
    uint32_t cloud_sky_ao_trace_sample_count; /* [10] */
    float    cloud_uv_noise_sample_acceptance_weight; /* [20] */
    float    cloud_min_distance_km_to_enable_reprojection; /* [0] */
    float    cloud_min_distance_km_to_disable_disocclusion; /* [5] */
    float    cloud_local_lights_shadow_sample_count; /* [12] */
    /* Local fog volumes. */
    uint32_t local_fog_flags;                 /* AGES_SKY_LFOG_* [INTO_VOLUMETRIC_FOG] */
    uint32_t local_fog_tile_pixel_size;       /* [128] */
    uint32_t local_fog_tile_max_instance_count; /* [32] <= AGES_SKY_MAX_FOG_VOLUMES_PER_VIEW */
    float    local_fog_global_start_distance_m; /* [10] */
    float    local_fog_max_density_into_volumetric_fog; /* [0.01] */
} ages_sky_quality;
#define AGES_SKY_QUALITY_VERSION 1u
AGES_ASSERT_SIZE(ages_sky_quality, 256);

/* ---- sky ------------------------------------------------------------------- */

typedef struct ages_sky_desc {
    uint32_t size; uint32_t version;  /* AGES_SKY_DESC_VERSION */
    int32_t  quality_preset;          /* AGES_SKY_PRESET_* used until set_quality */
    uint32_t view_capacity;           /* hint, 0 = default (4) */
    uint32_t fog_volume_capacity;     /* hint, 0 = default (64) */
    uint32_t _pad0;
    uint64_t user;                    /* returned by sky_info */
} ages_sky_desc;
#define AGES_SKY_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_sky_desc, 32);

/* ---- atmosphere (UE sky atmosphere component; defaults = Earth) ------------ */

/* Where the planet sits. Positions are host positions in host units. */
#define AGES_SKY_PLANET_TOP_AT_ORIGIN       0 /* ground at the world origin: centre = -up * radius [default] */
#define AGES_SKY_PLANET_TOP_AT_POSITION     1 /* ground at `position` */
#define AGES_SKY_PLANET_CENTER_AT_POSITION  2 /* centre at `position` (space scenes) */

/* ages_sky_atmosphere.flags */
#define AGES_SKY_ATMOSPHERE_HOLDOUT          (1u << 0)
#define AGES_SKY_ATMOSPHERE_RENDER_IN_MAIN   (1u << 1) /* [set] */

/* Scattering/absorption: colour x scale, both per kilometre, as in UE's UI.
 * Exponential distributions are scale heights in km. The absorption (ozone)
 * profile is a tent: zero below tip - width, rising to tip_value at
 * tip_altitude, falling to zero at tip + width. */
typedef struct ages_sky_atmosphere {
    uint32_t size; uint32_t version;          /* AGES_SKY_ATMOSPHERE_VERSION */
    uint32_t enabled;
    uint32_t flags;                           /* AGES_SKY_ATMOSPHERE_* */
    int32_t  placement;                       /* AGES_SKY_PLANET_* */
    ages_vec3 position;                       /* placement position (host units) */
    float    ground_radius_km;                /* [6360] 0.1..10000 */
    float    atmosphere_height_km;            /* [60] >= 0.1 */
    float    multi_scattering_factor;         /* [1] 0..100 */
    float    trace_sample_count_scale;        /* [1] >= 0.25 */
    ages_sky_rgb ground_albedo;               /* [0.402 grey: sRGB 170] linear */
    ages_sky_rgb rayleigh_scattering;         /* [0.175287, 0.409607, 1] */
    float    rayleigh_scattering_scale_per_km;/* [0.0331] */
    float    rayleigh_exponential_distribution_km; /* [8] >= 0.001 */
    ages_sky_rgb mie_scattering;              /* [1, 1, 1] */
    float    mie_scattering_scale_per_km;     /* [0.003996] */
    ages_sky_rgb mie_absorption;              /* [1, 1, 1] */
    float    mie_absorption_scale_per_km;     /* [0.000444] */
    float    mie_anisotropy;                  /* [0.8] 0..0.999 */
    float    mie_exponential_distribution_km; /* [1.2] >= 0.001 */
    ages_sky_rgb absorption;                  /* [0.345561, 1, 0.045189] */
    float    absorption_scale_per_km;         /* [0.001881] */
    float    absorption_tip_altitude_km;      /* [25] */
    float    absorption_tip_value;            /* [1] */
    float    absorption_width_km;             /* [15] */
    ages_sky_rgb sky_luminance_factor;        /* [1, 1, 1] art direction */
    ages_sky_rgb sky_and_ap_luminance_factor; /* [1, 1, 1] */
    float    aerial_perspective_view_distance_scale; /* [1] */
    float    height_fog_contribution;         /* [1] */
    float    transmittance_min_light_elevation_rad; /* [-pi/2] */
    float    aerial_perspective_start_depth_km;     /* [0.1] */
} ages_sky_atmosphere;
#define AGES_SKY_ATMOSPHERE_VERSION 1u
AGES_ASSERT_SIZE(ages_sky_atmosphere, 188);

/* ---- exponential height fog (UE exponential height fog component) ---------- */

/* ages_sky_height_fog.flags */
#define AGES_SKY_FOG_VOLUMETRIC              (1u << 0) /* froxel volumetric fog */
#define AGES_SKY_FOG_HOLDOUT                 (1u << 1)
#define AGES_SKY_FOG_RENDER_IN_MAIN          (1u << 2) /* [set] */
#define AGES_SKY_FOG_VISIBLE_IN_REFLECTIONS  (1u << 3) /* [set] */
#define AGES_SKY_FOG_VISIBLE_IN_SKY_CAPTURE  (1u << 4) /* [set] */
#define AGES_SKY_FOG_INSCATTERING_TEXTURE    (1u << 5) /* host binds an inscattering cubemap */
#define AGES_SKY_FOG_OVERRIDE_LIGHT_COLORS   (1u << 6) /* volumetric fog: light colours from the fog inscattering colours */
#define AGES_SKY_FOG_MATCH_VOLUMETRIC        (1u << 7) /* UE "height fog matches volumetric fog" project mode */

/* Densities and falloffs are per metre (UE's UI values x 0.1: UE stores
 * value / 1000 per centimetre). The falloff is the base-2 exponent rate, as in
 * UE: density(h) = density * 2^(-falloff * (h - fog_height)). The fog height
 * is dot(origin, space.up) in host units, plus the layer's offset. */
typedef struct ages_sky_height_fog {
    uint32_t size; uint32_t version;          /* AGES_SKY_HEIGHT_FOG_VERSION */
    uint32_t enabled;
    uint32_t flags;                           /* AGES_SKY_FOG_* */
    ages_vec3 origin;                         /* host position of the fog actor */
    float    density_per_m;                   /* [0.002]  (UE FogDensity 0.02) */
    float    height_falloff_per_m;            /* [0.02]   (UE FogHeightFalloff 0.2) */
    float    second_density_per_m;            /* [0] */
    float    second_height_falloff_per_m;     /* [0.02] */
    float    second_height_offset_m;          /* [0] */
    ages_sky_rgb inscattering_luminance;      /* [0, 0, 0] cd/m2 (UE FogInscatteringLuminance) */
    float    max_opacity;                     /* [1] */
    ages_sky_rgb directional_inscattering_luminance; /* [0, 0, 0] */
    float    directional_inscattering_exponent;      /* [4] */
    float    directional_inscattering_start_distance_m; /* [100] */
    float    start_distance_m;                /* [0] */
    float    end_distance_m;                  /* [0] = none */
    float    cutoff_distance_m;               /* [0] = none */
    ages_sky_rgb sky_atmosphere_ambient_contribution_color_scale; /* [1, 1, 1] */
    float    inscattering_texture_angle_rad;  /* [0] cubemap rotation about up */
    ages_sky_rgb inscattering_texture_tint;   /* [1, 1, 1] */
    float    fully_directional_inscattering_distance_m; /* [1000] */
    float    non_directional_inscattering_distance_m;   /* [10] */
    float    inscattering_texture_mip_count;  /* host's cubemap mip count, 1 if none */
    float    sky_light_affects_fog_strength;  /* [0] */
    float    sky_light_affects_fog_roughness; /* [0.15] */
    /* Volumetric fog. */
    float    volumetric_scattering_distribution; /* [0.2] phase g, -0.99..0.99 */
    ages_sky_rgb volumetric_albedo;           /* [1, 1, 1] */
    ages_sky_rgb volumetric_emissive;         /* [0, 0, 0] */
    float    volumetric_extinction_scale;     /* [1] */
    float    volumetric_distance_m;           /* [60] beyond the start distance */
    float    volumetric_start_distance_m;     /* [0] */
    float    volumetric_near_fade_in_distance_m; /* [0] */
    float    volumetric_static_lighting_scattering_intensity; /* [1] reserved: no baked lighting yet */
} ages_sky_height_fog;
#define AGES_SKY_HEIGHT_FOG_VERSION 1u
AGES_ASSERT_SIZE(ages_sky_height_fog, 192);

/* ---- volumetric clouds (UE volumetric cloud component + our cloud model) --- */

/* ages_sky_clouds.tracing_max_distance_mode */
#define AGES_SKY_CLOUD_MAX_FROM_LAYER_ENTRY 0 /* [default] */
#define AGES_SKY_CLOUD_MAX_FROM_CAMERA      1

/* ages_sky_clouds.flags */
#define AGES_SKY_CLOUDS_PER_SAMPLE_LIGHT_TRANSMITTANCE (1u << 0)
#define AGES_SKY_CLOUDS_HOLDOUT                        (1u << 1)
#define AGES_SKY_CLOUDS_RENDER_IN_MAIN                 (1u << 2) /* [set] */
#define AGES_SKY_CLOUDS_VISIBLE_IN_SKY_CAPTURE         (1u << 3) /* [set] */

/* Our fixed, parameterised density model. UE's clouds are a user material
 * graph; AGES ships this model instead (OWN code, not derived), plus a shader
 * hook (AGES_SKY_CLOUD_MODEL) for a custom function. Noise scales are
 * repetitions per km of the generated tiling volumes. */
typedef struct ages_sky_cloud_model {
    float    coverage;                        /* [0.5] 0..1, multiplies the coverage map */
    float    density_per_m;                   /* [0.06] extinction at full density */
    float    shape_noise_tiles_per_km;        /* [0.12] */
    float    detail_noise_tiles_per_km;       /* [1.2] */
    float    detail_erosion;                  /* [0.35] 0..1 */
    float    coverage_map_tiles_per_km;       /* [0.02] */
    float    bottom_softness;                 /* [0.1] normalised layer height */
    float    top_softness;                    /* [0.35] */
    float    anvil_bias;                      /* [0] 0..1, widens tops */
    ages_vec3 wind_velocity_m_per_s;          /* [10, 0, 0] host axes; the up component lifts the noise */
    ages_sky_rgb albedo;                      /* [1, 1, 1] */
    ages_sky_rgb emissive;                    /* [0, 0, 0] cd/m2 */
    float    phase_g;                         /* [0.6] forward lobe */
    float    phase_g2;                        /* [-0.3] backward lobe */
    float    phase_blend;                     /* [0.5] */
    float    ms_scattering_factor;            /* [0.5] multi-scattering octaves (UE advanced output) */
    float    ms_extinction_factor;            /* [0.5] */
    float    ms_phase_factor;                 /* [0.5] */
    uint32_t seed;                            /* noise volume seed */
    uint32_t _pad0;
} ages_sky_cloud_model;
AGES_ASSERT_SIZE(ages_sky_cloud_model, 104);

typedef struct ages_sky_clouds {
    uint32_t size; uint32_t version;          /* AGES_SKY_CLOUDS_VERSION */
    uint32_t enabled;
    uint32_t flags;                           /* AGES_SKY_CLOUDS_* */
    float    layer_bottom_altitude_km;        /* [5] */
    float    layer_height_km;                 /* [10] */
    float    tracing_start_max_distance_km;   /* [350] */
    float    tracing_start_distance_from_camera_km; /* [0] */
    int32_t  tracing_max_distance_mode;       /* AGES_SKY_CLOUD_MAX_* */
    float    tracing_max_distance_km;         /* [50] */
    float    planet_radius_km;                /* [6360] used only without an atmosphere */
    ages_sky_rgb ground_albedo;               /* [0.402 grey] */
    float    sky_light_cloud_bottom_occlusion;/* [0.5] */
    float    view_sample_count_scale;         /* [1] */
    float    reflection_view_sample_count_scale; /* [1] */
    float    shadow_view_sample_count_scale;  /* [1] */
    float    shadow_reflection_view_sample_count_scale; /* [1] */
    float    shadow_tracing_distance_km;      /* [15] >= 0.1 */
    float    stop_tracing_transmittance_threshold; /* [0.005] */
    float    ap_rayleigh_start_distance_km;   /* [0] */
    float    ap_rayleigh_fade_distance_km;    /* [0] */
    float    ap_mie_start_distance_km;        /* [0] */
    float    ap_mie_fade_distance_km;         /* [0] */
    ages_sky_cloud_model model;
} ages_sky_clouds;
#define AGES_SKY_CLOUDS_VERSION 1u
AGES_ASSERT_SIZE(ages_sky_clouds, 204);

/* ---- atmosphere lights (sun, moon) ---------------------------------------- */

/* ages_sky_light.flags */
#define AGES_SKY_LIGHT_ENABLED                (1u << 0)
#define AGES_SKY_LIGHT_CAST_CLOUD_SHADOWS     (1u << 1)
#define AGES_SKY_LIGHT_PER_PIXEL_TRANSMITTANCE (1u << 2) /* shaders apply transmittance per pixel */
#define AGES_SKY_LIGHT_CLOUD_RECEIVE_SHADOWMAP (1u << 3) /* clouds sample the host shadow map */
#define AGES_SKY_LIGHT_FOG_SUN                (1u << 4) /* light 0 drives height-fog directional inscattering */

/* Defaults follow UE's directional light (verify against
 * Engine/Source/Runtime/Engine/Private/Components/DirectionalLightComponent.cpp). */
typedef struct ages_sky_light {
    ages_vec3 direction_to_light;             /* unit, host space (opposite of the light's travel direction) */
    float    illuminance_lux;                 /* [10] outside the atmosphere */
    ages_sky_rgb color;                       /* [1, 1, 1] linear */
    float    disc_half_apex_angle_rad;        /* [0.004675] = half of 0.5357 deg */
    ages_sky_rgb disc_color_scale;            /* [1, 1, 1] */
    float    cloud_shadow_strength;           /* [1] */
    float    cloud_shadow_on_atmosphere_strength; /* [1] */
    float    cloud_shadow_on_surface_strength;    /* [1] */
    float    cloud_shadow_extent_km;          /* [150] */
    float    cloud_shadow_map_resolution_scale;   /* [1] */
    float    cloud_shadow_ray_sample_count_scale; /* [1] */
    float    cloud_shadow_depth_bias;         /* [0] */
    ages_sky_rgb cloud_scattered_luminance_scale; /* [1, 1, 1] */
    uint32_t flags;                           /* AGES_SKY_LIGHT_* */
} ages_sky_light;
AGES_ASSERT_SIZE(ages_sky_light, 88);

/* Result of lights_evaluate: what the host's own directional light should emit
 * so that surfaces lit by the engine match the sky. */
typedef struct ages_sky_light_result {
    ages_sky_rgb transmittance;               /* through the atmosphere at the camera's ground point */
    float    disc_luminance_scalar;           /* outer-space disc luminance (cd/m2), before colour */
    ages_sky_rgb ground_illuminance_lux;      /* illuminance_lux * color * transmittance */
    uint32_t flags;                           /* copy of the light's flags */
} ages_sky_light_result;
AGES_ASSERT_SIZE(ages_sky_light_result, 32);

/* ---- local fog volumes (UE local fog volume component) --------------------- */

/* The volume is a sphere of radius 5 m x max(scale) around the transform. Its
 * height-fog part runs along the transform's own up axis (space->up rotated by
 * transform.rot). Densities are relative to the unit sphere, as in UE. */
typedef struct ages_sky_fog_volume_desc {
    ages_transform transform;                 /* host space */
    float    radial_density;                  /* [1] 0..2 */
    float    height_density;                  /* [1] 0..2 */
    float    height_falloff;                  /* [1000] 1..5000 (UE UI value) */
    float    height_offset;                   /* [0] -2..2, unit-sphere units */
    float    phase_g;                         /* [0.2] 0..0.999 */
    ages_sky_rgb albedo;                      /* [1, 1, 1] 0..1 */
    ages_sky_rgb emissive;                    /* [0, 0, 0] */
    float    start_distance_m;                /* [0] */
    int32_t  sort_priority;                   /* [0] -127..127, higher draws later */
    uint32_t enabled;
} ages_sky_fog_volume_desc;
AGES_ASSERT_SIZE(ages_sky_fog_volume_desc, 104);

/* ---- views and frames -------------------------------------------------------- */

#define AGES_SKY_VIEW_MAIN              0 /* game camera: full temporal history */
#define AGES_SKY_VIEW_REFLECTION        1 /* probe/capture: no temporal history, reflection sample counts */
#define AGES_SKY_VIEW_SKY_CAPTURE       2 /* 360 capture for ambient/reflection (UE real-time sky capture) */

typedef struct ages_sky_view_desc {
    uint32_t size; uint32_t version;          /* AGES_SKY_VIEW_DESC_VERSION */
    int32_t  kind;                            /* AGES_SKY_VIEW_* */
    uint32_t flags;                           /* reserved, 0 */
    uint64_t user;
} ages_sky_view_desc;
#define AGES_SKY_VIEW_DESC_VERSION 1u
AGES_ASSERT_SIZE(ages_sky_view_desc, 24);

/* ages_sky_frame_input.clip_flags: the host GPU's clip-space conventions. */
#define AGES_SKY_CLIP_DEPTH_ZERO_TO_ONE (1u << 0) /* NDC z in [0,1] (D3D/Vulkan/Metal); else [-1,1] (GL) */
#define AGES_SKY_CLIP_REVERSED_Z        (1u << 1) /* far plane at NDC z = 0 */
#define AGES_SKY_CLIP_UV_Y_DOWN         (1u << 2) /* texture v = 0 at the top of the screen */
#define AGES_SKY_CLIP_ORTHOGRAPHIC      (1u << 3)

/* ages_sky_frame_input.flags */
#define AGES_SKY_FRAME_CAMERA_CUT       (1u << 0) /* drop every temporal history */
#define AGES_SKY_FRAME_FOG_SHOW         (1u << 1) /* [set] fog show flag; clear to hide fog and aerial perspective */

typedef struct ages_sky_frame_input {
    uint32_t size; uint32_t version;          /* AGES_SKY_FRAME_INPUT_VERSION */
    double   camera_position[3];              /* host world position, host units (double for large worlds) */
    ages_vec3 camera_forward;                 /* unit, host space */
    uint32_t clip_flags;                      /* AGES_SKY_CLIP_* */
    /* Camera-relative world -> clip, column-major, column vectors, host GPU
     * convention, WITHOUT temporal-AA jitter. */
    float    camera_relative_to_clip[16];
    ages_vec3 jitter_pixels;                  /* x, y: this frame's TAA jitter in pixels; z unused (0) */
    float    near_plane;                      /* host units */
    uint32_t viewport_width;                  /* pixels of the view rect */
    uint32_t viewport_height;
    uint32_t buffer_width;                    /* pixels of the render target (>= viewport) */
    uint32_t buffer_height;
    uint32_t frame_index;                     /* host frame counter, monotonic */
    uint32_t flags;                           /* AGES_SKY_FRAME_* */
    float    delta_time;                      /* seconds since the previous build_frame of this view */
    float    pre_exposure;                    /* > 0: multiplies every luminance the shaders write (UE PreExposure) */
} ages_sky_frame_input;
#define AGES_SKY_FRAME_INPUT_VERSION 1u
AGES_ASSERT_SIZE(ages_sky_frame_input, 160);

/* ages_sky_frame_output.dirty: GPU work the engine must redo this frame. */
#define AGES_SKY_DIRTY_TRANSMITTANCE_LUT   (1u << 0)
#define AGES_SKY_DIRTY_MULTI_SCATTERING    (1u << 1)
#define AGES_SKY_DIRTY_DISTANT_SKY_LIGHT   (1u << 2)
#define AGES_SKY_DIRTY_RESOURCES           (1u << 3) /* some size in `sizes` changed: reallocate */
#define AGES_SKY_DIRTY_CLOUD_HISTORY       (1u << 4) /* cloud reconstruction history invalid */
#define AGES_SKY_DIRTY_FOG_HISTORY         (1u << 5) /* volumetric fog history invalid */
#define AGES_SKY_DIRTY_CLOUD_NOISE         (1u << 6) /* cloud noise volumes must be regenerated (seed) */
#define AGES_SKY_DIRTY_AMBIENT             (1u << 7) /* sky changed enough to refresh ambient SH / reflection */

/* ages_sky_frame_output.passes: passes to run for this view this frame. */
#define AGES_SKY_PASS_SKY_VIEW_LUT         (1u << 0)
#define AGES_SKY_PASS_AP_VOLUME            (1u << 1)
#define AGES_SKY_PASS_SKY                  (1u << 2) /* draws the sky where depth is far (replaces the skybox) */
#define AGES_SKY_PASS_AERIAL_PERSPECTIVE   (1u << 3) /* on opaque, inside the fog composite */
#define AGES_SKY_PASS_HEIGHT_FOG           (1u << 4)
#define AGES_SKY_PASS_VOLUMETRIC_FOG       (1u << 5)
#define AGES_SKY_PASS_CLOUD_SHADOW_0       (1u << 6)
#define AGES_SKY_PASS_CLOUD_SHADOW_1       (1u << 7)
#define AGES_SKY_PASS_CLOUD_SKY_AO         (1u << 8)
#define AGES_SKY_PASS_CLOUDS               (1u << 9)
#define AGES_SKY_PASS_LOCAL_FOG            (1u << 10)
#define AGES_SKY_PASS_SECOND_LIGHT         (1u << 11) /* permutation: light 1 contributes */

/* Every GPU resource size the engine must allocate. 0 = not needed. */
typedef struct ages_sky_resource_sizes {
    uint32_t transmittance_lut[2];
    uint32_t multi_scattering_lut[2];
    uint32_t sky_view_lut[2];
    uint32_t ap_volume[3];
    uint32_t transmittance_format;            /* 0 RGBA16F, 1 RGBA32F, 2 RGBA8 (sqrt) */
    uint32_t lut_format;                      /* 0 RGBA16F, 1 RGBA32F */
    uint32_t fog_grid_view[3];                /* froxels covering the view rect */
    uint32_t fog_grid_resource[3];            /* froxels covering the buffer (allocate this) */
    uint32_t cloud_trace[2];                  /* tracing render target */
    uint32_t cloud_reconstruct[2];            /* reconstruction targets (two, ping-pong) */
    uint32_t cloud_shadow_map[2];             /* per light, square */
    uint32_t cloud_sky_ao;                    /* square */
    uint32_t local_fog_tiles[3];              /* x, y, slices (count + max instances) */
    uint32_t _pad0;
} ages_sky_resource_sizes;
AGES_ASSERT_SIZE(ages_sky_resource_sizes, 112);

typedef struct ages_sky_frame_output {
    uint32_t size; uint32_t version;          /* AGES_SKY_FRAME_OUTPUT_VERSION; the caller sets both */
    uint32_t dirty;                           /* AGES_SKY_DIRTY_* */
    uint32_t passes;                          /* AGES_SKY_PASS_* */
    uint32_t fog_volume_count;                /* records written to out_fog_volumes */
    uint32_t cloud_reconstruct_index;         /* which reconstruct target is current (0/1) */
    uint32_t lut_version;                     /* changes when the transmittance/MS inputs change */
    uint32_t _pad0;
    ages_sky_resource_sizes sizes;
    ages_sky_light_result lights[2];
} ages_sky_frame_output;
#define AGES_SKY_FRAME_OUTPUT_VERSION 1u
AGES_ASSERT_SIZE(ages_sky_frame_output, 208);

typedef struct ages_sky_info {
    uint32_t size; uint32_t version;          /* AGES_SKY_INFO_VERSION; the caller sets both */
    uint32_t view_count;
    uint32_t fog_volume_count;
    uint32_t lut_version;
    uint32_t _pad0;
    uint64_t user;
} ages_sky_info;
#define AGES_SKY_INFO_VERSION 1u
AGES_ASSERT_SIZE(ages_sky_info, 32);

/* ---- GPU constant blocks ------------------------------------------------------ *
 * Shared byte-for-byte with HLSL. Grammar (enforced by scripts/gen_sky_hlsl.py):
 * structs named ages_sky_gpu_* contain only ages_sky_f4 / ages_sky_u4 /
 * ages_sky_m4 fields or fixed arrays of them, so every field starts on a
 * 16-byte boundary and the C layout equals the HLSL cbuffer packing. Matrices
 * are column-major float[16] (HLSL default column_major packing; mul(M, v)).
 * Distances are in host units unless the field says _km. "cr" = camera-relative. */
typedef struct ages_sky_f4 { float x, y, z, w; } ages_sky_f4;
typedef struct ages_sky_u4 { uint32_t x, y, z, w; } ages_sky_u4;
typedef struct ages_sky_m4 { float m[16]; } ages_sky_m4;
AGES_ASSERT_SIZE(ages_sky_f4, 16);
AGES_ASSERT_SIZE(ages_sky_u4, 16);
AGES_ASSERT_SIZE(ages_sky_m4, 64);

typedef struct ages_sky_gpu_view {
    ages_sky_m4 cr_to_clip;                   /* jittered, as rasterised this frame */
    ages_sky_m4 clip_to_cr;                   /* inverse of cr_to_clip */
    ages_sky_m4 cr_to_clip_unjittered;
    ages_sky_m4 clip_to_cr_unjittered;
    ages_sky_m4 prev_cr_to_clip_unjittered;   /* previous frame, re-based on this frame's camera */
    ages_sky_m4 sky_view_lut_referential;     /* world dir -> sky-view LUT frame (upper 3x3; rows: forward, left, up) */
    ages_sky_f4 camera_position;              /* xyz host world position (float), w near plane */
    ages_sky_f4 view_forward;                 /* xyz, w 1 if orthographic */
    ages_sky_f4 up;                           /* xyz space->up, w world_to_km */
    ages_sky_f4 units;                        /* x km_to_world, y world_to_m, z m_to_world, w meters_per_unit */
    ages_sky_f4 viewport;                     /* x w, y h, z 1/w, w 1/h */
    ages_sky_f4 buffer;                       /* x w, y h, z 1/w, w 1/h */
    ages_sky_f4 jitter;                       /* xy this frame (pixels), zw previous frame */
    ages_sky_f4 exposure;                     /* x pre_exposure, y 1/pre_exposure, z far depth (NDC), w ndc_to_uv_y_sign */
    ages_sky_f4 time;                         /* x seconds (wrapped at 4096), y delta, z,w 0 */
    ages_sky_u4 frame;                        /* x frame index, y frame mod 8, z clip_flags, w view kind */
} ages_sky_gpu_view;

typedef struct ages_sky_gpu_lights {
    ages_sky_f4 direction[2];                 /* xyz toward light (host space), w cos(disc half apex) */
    ages_sky_f4 illuminance_outer_space[2];   /* rgb lux * colour, w enabled (0/1) */
    ages_sky_f4 disc_luminance[2];            /* rgb outer-space disc luminance * disc colour scale, w per-pixel transmittance (0/1) */
    ages_sky_f4 ground_transmittance[2];      /* rgb CPU transmittance (lights_evaluate), w cloud shadow on surface strength */
} ages_sky_gpu_lights;

typedef struct ages_sky_gpu_atmosphere {
    ages_sky_f4 radii;                        /* x bottom_radius_km, y top_radius_km, z multi_scattering_factor, w enabled */
    ages_sky_f4 rayleigh;                     /* xyz scattering per km, w density_exp_scale (-1/H km) */
    ages_sky_f4 mie_scattering;               /* xyz per km, w density_exp_scale */
    ages_sky_f4 mie_extinction;               /* xyz per km, w phase g */
    ages_sky_f4 mie_absorption;               /* xyz per km, w 0 */
    ages_sky_f4 absorption;                   /* xyz extinction per km, w density0_layer_width_km */
    ages_sky_f4 absorption_density;           /* x density0_constant, y density0_linear, z density1_constant, w density1_linear */
    ages_sky_f4 ground_albedo;                /* xyz, w height_fog_contribution */
    ages_sky_f4 sky_luminance_factor;         /* xyz, w aerial_perspective_view_distance_scale */
    ages_sky_f4 sky_ap_luminance_factor;      /* xyz, w fog show flag factor (0/1) */
    ages_sky_f4 planet;                       /* xyz planet centre relative to the camera (km, host axes), w view height km */
    ages_sky_f4 sky_camera;                   /* xyz sky camera relative to the planet centre (km), w 0 */
    ages_sky_f4 sample_counts;                /* x min, y max, z 1/distance_to_max (1/km), w transmittance LUT samples */
    ages_sky_f4 fast_sky_sample_counts;       /* x min, y max, z 1/distance_to_max (1/km), w multi-scattering samples */
    ages_sky_f4 transmittance_lut_size;       /* x w, y h, z 1/w, w 1/h */
    ages_sky_f4 multi_scattering_lut_size;
    ages_sky_f4 sky_view_lut_size;
    ages_sky_f4 ap_volume_size;               /* x w, y h, z 1/w, w 1/h */
    ages_sky_f4 ap_volume_depth;              /* x slices, y 1/slices, z slice length km, w 1/slice length */
    ages_sky_f4 ap_misc;                      /* x samples per slice, y start depth km, z apply on opaque (0/1), w distant sky light altitude km */
} ages_sky_gpu_atmosphere;

typedef struct ages_sky_gpu_height_fog {
    ages_sky_f4 params;                       /* x collapsed density0, y falloff0 (per unit), z max observer height, w start distance */
    ages_sky_f4 params2;                      /* x collapsed density1, y falloff1, z density1, w height1 */
    ages_sky_f4 params3;                      /* x density0, y height0, z inscattering texture (0/1), w cutoff distance */
    ages_sky_f4 color;                        /* rgb inscattering luminance, w 1 - max opacity */
    ages_sky_f4 directional_light;            /* xyz direction toward light, w start distance (-1 = off) */
    ages_sky_f4 directional_color;            /* rgb, w exponent */
    ages_sky_f4 inscattering_texture;         /* x 1/range, y -non_directional/range, z mip count, w end distance */
    ages_sky_f4 cubemap_rotation;             /* x sin, y cos, z sky light strength, w sky light roughness */
    ages_sky_f4 sky_ambient_scale;            /* rgb sky atmosphere ambient contribution scale, w enabled */
    ages_sky_f4 volumetric;                   /* x start distance, y 1/near fade-in, z phase g, w apply (0/1) */
    ages_sky_f4 volumetric_albedo;            /* rgb, w max distance */
} ages_sky_gpu_height_fog;

typedef struct ages_sky_gpu_volumetric_fog {
    ages_sky_u4 view_grid;                    /* xyz froxels, w pixel size */
    ages_sky_u4 resource_grid;                /* xyz froxels, w history miss supersample count */
    ages_sky_f4 grid_z_params;                /* x B, y O, z S (slice = log2(z*B+O)*S), w max distance */
    ages_sky_f4 sv_pos_to_volume_uv;          /* xy, zw uv max for sampling */
    ages_sky_f4 prev_uv_max;                  /* xy previous frame uv max for temporal blend, z history weight (0 = invalid), w history pre-exposure */
    ages_sky_f4 jitter[16];                   /* xyz froxel-space offsets; [0] this frame, [1..n) history-miss supersamples */
    ages_sky_f4 inscattering;                 /* rgb height-fog inscattering colour, w light soft fading */
    ages_sky_f4 directional_inscattering;     /* rgb, w extinction scale */
    ages_sky_f4 emissive;                     /* rgb global emissive (scaled), w inverse squared light distance bias scale */
    ages_sky_f4 albedo;                       /* rgb, w static lighting scattering intensity */
    ages_sky_f4 depth_offset;                 /* x grid centre offset from depth buffer, y threshold, z local fog max density, w local fog into fog (0/1) */
} ages_sky_gpu_volumetric_fog;

typedef struct ages_sky_gpu_clouds {
    ages_sky_f4 layer;                        /* x planet radius km, y bottom radius km, z top radius km, w enabled */
    ages_sky_f4 layer_center_km;              /* xyz layer (planet) centre relative to the camera, km; w 0 */
    ages_sky_f4 ground_albedo;                /* rgb, w sky light cloud bottom visibility */
    ages_sky_f4 tracing;                      /* x start distance from camera, y start max distance, z max distance, w max distance mode */
    ages_sky_f4 samples;                      /* x clamp, y min, z max, w 1/distance to sample count max (1/unit) */
    ages_sky_f4 shadow;                       /* x shadow sample count max, y shadow tracing max distance, z stop transmittance, w step on zero density */
    ages_sky_f4 scattered_luminance_scale[2]; /* rgb, w 0 */
    ages_sky_f4 shadow_map_params[2];         /* x far depth km, y strength, z depth bias, w sample count */
    ages_sky_f4 shadow_map_size[2];           /* x w, y h, z 1/w, w 1/h */
    ages_sky_f4 shadow_map_tracing_size[2];
    ages_sky_f4 shadow_map_tracing_scale_offset[2]; /* xy scale, zw pixel offset */
    ages_sky_m4 shadow_map_cr_to_light_clip[2];     /* our own convention: x,y in [-1,1], z in [0,1], reversed */
    ages_sky_m4 shadow_map_light_clip_to_cr[2];
    ages_sky_f4 shadow_map_light_dir[2];      /* xyz travel direction of the light, w temporal new-sample weight */
    ages_sky_f4 shadow_map_light_pos[2];      /* xyz camera-relative, w cosine of the history cut angle */
    ages_sky_f4 shadow_map_anchor_pos[2];     /* xyz camera-relative snapped ground anchor, w 0 */
    ages_sky_f4 sky_ao;                       /* x far depth km, y strength, z sample count, w enabled */
    ages_sky_f4 sky_ao_size;
    ages_sky_m4 sky_ao_cr_to_clip;
    ages_sky_m4 sky_ao_clip_to_cr;
    ages_sky_f4 sky_ao_trace_dir;             /* xyz, w 0 */
    ages_sky_u4 render;                       /* x rt mode, y upsampling mode, z noise frame index mod pattern, w history valid */
    ages_sky_u4 tracing_pixel;                /* xy current pixel offset, z trace downsample, w reconstruct downsample */
    ages_sky_f4 trace_size;                   /* x w, y h, z 1/w, w 1/h (view rect of the trace target) */
    ages_sky_f4 reconstruct_size;
    ages_sky_f4 reconstruct_uv;               /* xy uv scale, zw uv max */
    ages_sky_f4 reprojection;                 /* x uv noise acceptance weight, y min km enable reprojection, z min km disable disocclusion, w history pre-exposure */
    ages_sky_f4 ap_fade;                      /* x rayleigh start km, y 1/rayleigh fade km, z mie start km, w 1/mie fade km */
    ages_sky_u4 features;                     /* x AGES_SKY_CLOUD_* quality flags, y AGES_SKY_CLOUDS_* flags, z local light shadow samples, w 0 */
    /* Our cloud model (not derived). */
    ages_sky_f4 model_shape;                  /* x coverage, y density per unit, z shape tiles per unit, w detail tiles per unit */
    ages_sky_f4 model_profile;                /* x erosion, y bottom softness, z top softness, w anvil bias */
    ages_sky_f4 model_wind_offset;            /* xyz accumulated wind offset (host units, wrapped to the noise period), w coverage map tiles per unit */
    ages_sky_f4 model_albedo;                 /* rgb, w phase blend */
    ages_sky_f4 model_phase;                  /* x g, y g2, z ms scattering, w ms extinction */
    ages_sky_f4 model_emissive;               /* rgb, w ms phase */
} ages_sky_gpu_clouds;

typedef struct ages_sky_gpu_local_fog {
    ages_sky_u4 counts;                       /* x instance count, y tile pixel size, z tiles x, w tiles y */
    ages_sky_f4 params;                       /* x global start distance, y max density into fog, z into volumetric fog (0/1), w depth-bound start distance */
} ages_sky_gpu_local_fog;

/* One per view per frame. The engine uploads it unchanged as one constant buffer. */
typedef struct ages_sky_gpu_constants {
    ages_sky_gpu_view view;
    ages_sky_gpu_lights lights;
    ages_sky_gpu_atmosphere atmosphere;
    ages_sky_gpu_height_fog height_fog;
    ages_sky_gpu_volumetric_fog volumetric_fog;
    ages_sky_gpu_clouds clouds;
    ages_sky_gpu_local_fog local_fog;
} ages_sky_gpu_constants;
AGES_ASSERT_SIZE(ages_sky_gpu_view, 6 * 64 + 10 * 16);
AGES_ASSERT_SIZE(ages_sky_gpu_lights, 8 * 16);
AGES_ASSERT_SIZE(ages_sky_gpu_atmosphere, 20 * 16);
AGES_ASSERT_SIZE(ages_sky_gpu_height_fog, 11 * 16);
AGES_ASSERT_SIZE(ages_sky_gpu_volumetric_fog, 26 * 16);
AGES_ASSERT_SIZE(ages_sky_gpu_clouds, 6 * 64 + 39 * 16);
AGES_ASSERT_SIZE(ages_sky_gpu_local_fog, 2 * 16);
AGES_ASSERT_SIZE(ages_sky_gpu_constants, 2624);

/* One local fog volume as the shaders read it (UE's packed instance layout:
 * fp32 position and scale, fp16 rotation rows, 11-11-10 and unorm8 params).
 * Written by build_frame, sorted and capped per view. */
typedef struct ages_sky_gpu_fog_volume {
    uint32_t data0[4];
    uint32_t data1[4];
    uint32_t data2[4];
} ages_sky_gpu_fog_volume;
AGES_ASSERT_SIZE(ages_sky_gpu_fog_volume, 48);

/* ---- function table ------------------------------------------------------------ */

typedef struct ages_sky_api {
    uint32_t size; uint32_t version; /* sizeof(ages_sky_api), AGES_SKY_API_MINOR */

    /* ANY: fill `out` (size/version set by the caller) with a preset. */
    ages_result (AGES_CALL *quality_preset)(ages_plugin_ctx* ctx, int32_t preset, ages_sky_quality* out);
    /* ANY: UE 5.9 component defaults (Earth atmosphere, default fog, default clouds,
     * a sun at 10 lux, a 5 m fog volume). The caller sets size and version. */
    ages_result (AGES_CALL *default_atmosphere)(ages_plugin_ctx* ctx, ages_sky_atmosphere* out);
    ages_result (AGES_CALL *default_height_fog)(ages_plugin_ctx* ctx, ages_sky_height_fog* out);
    ages_result (AGES_CALL *default_clouds)(ages_plugin_ctx* ctx, ages_sky_clouds* out);
    ages_result (AGES_CALL *default_light)(ages_plugin_ctx* ctx, ages_sky_light* out);
    ages_result (AGES_CALL *default_fog_volume)(ages_plugin_ctx* ctx, ages_sky_fog_volume_desc* out);

    /* MAIN */
    ages_result (AGES_CALL *sky_create)(ages_plugin_ctx* ctx, const ages_sky_desc* desc, ages_sky* out_sky);
    /* MAIN: destroys its views and fog volumes too. */
    ages_result (AGES_CALL *sky_destroy)(ages_plugin_ctx* ctx, ages_sky sky);
    /* READ */
    ages_result (AGES_CALL *sky_info)(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_info* out_info);

    /* MAIN: parameter blocks are copied, validated and clamped (the clamped copy
     * is what get_* returns). Changing a transmittance/multi-scattering input
     * bumps the LUT version; the next build_frame reports it in `dirty`. */
    ages_result (AGES_CALL *set_quality)(ages_plugin_ctx* ctx, ages_sky sky, const ages_sky_quality* quality);
    ages_result (AGES_CALL *set_atmosphere)(ages_plugin_ctx* ctx, ages_sky sky, const ages_sky_atmosphere* atmosphere);
    ages_result (AGES_CALL *set_height_fog)(ages_plugin_ctx* ctx, ages_sky sky, const ages_sky_height_fog* fog);
    ages_result (AGES_CALL *set_clouds)(ages_plugin_ctx* ctx, ages_sky sky, const ages_sky_clouds* clouds);
    /* MAIN: count <= AGES_SKY_MAX_LIGHTS; lights beyond count are disabled. */
    ages_result (AGES_CALL *set_lights)(ages_plugin_ctx* ctx, ages_sky sky, const ages_sky_light* lights, uint32_t count);
    /* READ: the stored (clamped) blocks; size/version set by the caller. */
    ages_result (AGES_CALL *get_quality)(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_quality* out);
    ages_result (AGES_CALL *get_atmosphere)(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_atmosphere* out);
    ages_result (AGES_CALL *get_height_fog)(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_height_fog* out);
    ages_result (AGES_CALL *get_clouds)(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_clouds* out);

    /* MAIN */
    ages_result (AGES_CALL *fog_volume_create)(ages_plugin_ctx* ctx, ages_sky sky, const ages_sky_fog_volume_desc* desc,
                                               ages_sky_fog_volume* out_volume);
    ages_result (AGES_CALL *fog_volume_destroy)(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_fog_volume volume);
    /* MAIN: stale handles are skipped; returns the first error. */
    ages_result (AGES_CALL *fog_volumes_update)(ages_plugin_ctx* ctx, ages_sky sky, const ages_sky_fog_volume* volumes,
                                                const ages_sky_fog_volume_desc* descs, uint32_t count);

    /* MAIN */
    ages_result (AGES_CALL *view_create)(ages_plugin_ctx* ctx, ages_sky sky, const ages_sky_view_desc* desc, ages_sky_view* out_view);
    ages_result (AGES_CALL *view_destroy)(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_view view);

    /* MAIN, once per view per rendered frame. Advances the view's temporal state
     * (frame counters, previous matrices, cloud pixel offsets, wind offset) and
     * writes the constants and, if out_fog_volumes is not null, the view's
     * sorted local fog volumes (ages_sky_gpu_fog_volume; at most
     * min(count, quality.local_fog_tile_max_instance_count)). `out` and
     * `out_constants` must not be null. */
    ages_result (AGES_CALL *build_frame)(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_view view,
                                         const ages_sky_frame_input* input, ages_sky_frame_output* out,
                                         ages_sky_gpu_constants* out_constants, const ages_view* out_fog_volumes);

    /* READ: transmittance through the atmosphere toward each direction, seen from
     * 500 m above the ground under the planet point nearest the origin of the
     * placement (UE GetTransmittanceAtGroundLevel). For host light colours and
     * CPU ambient. `directions` are unit vectors toward the light, host space. */
    ages_result (AGES_CALL *light_transmittance)(ages_plugin_ctx* ctx, ages_sky sky, const ages_vec3* directions,
                                                 ages_sky_rgb* out_transmittance, uint32_t count);
    /* READ: one result per configured light (count <= AGES_SKY_MAX_LIGHTS). */
    ages_result (AGES_CALL *lights_evaluate)(ages_plugin_ctx* ctx, ages_sky sky, ages_sky_light_result* out_results, uint32_t count);
} ages_sky_api;
AGES_ASSERT_SIZE(ages_sky_api, 8 + 26 * 8);

AGES_END_C

#endif /* AGES_SKY_H */
