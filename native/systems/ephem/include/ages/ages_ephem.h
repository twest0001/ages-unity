/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * ages_ephem.h - celestial ephemeris and day cycle. Public C API of the "ephem"
 * system library (docs/systems/ephem/DESIGN.md).
 *
 * The library answers "where are the sun, the moon, the planets and the stars
 * for this place and time" and runs a day cycle: a clock, daylight saving rules,
 * keyframed channels and blend modifiers. It owns no GPU resource and applies
 * nothing to a scene: the host reads the results.
 *
 * Units and conventions (ARCHITECTURE section 2):
 *   - ALL ANGLES ARE RADIANS (_rad), including latitude, longitude, right
 *     ascension and azimuth. Latitude is north-positive, longitude east-positive.
 *   - Azimuth is measured from north towards east, 0 .. 2*pi.
 *   - Time of day is local civil time in hours on a day of
 *     clock.day_length_hours (24 for a real day).
 *   - Julian dates named julian_date_utc are UTC; _tt is terrestrial time.
 *   - Directions are unit vectors in the host's space (ages_host_api.space),
 *     pointing FROM the observer TO the body. North is space->forward rotated by
 *     observer.north_offset_rad towards space->right; east is 90 degrees further.
 *
 * Threading (ARCHITECTURE section 4):
 *   MAIN  never concurrent with any other call into this system;
 *   READ  concurrent with other READ and RANGE calls;
 *   RANGE job-safe over a disjoint index range;
 *   ANY   pure function of its arguments, callable from any thread.
 *
 * Every table function takes the plugin context first and returns ages_result.
 * Structs with size/version: the caller sets both before the call, for inputs and
 * for outputs.
 */
#ifndef AGES_EPHEM_H
#define AGES_EPHEM_H

#include "ages/ages_plugin.h"

AGES_BEGIN_C

#define AGES_EPHEM_API_MAJOR 1u
#define AGES_EPHEM_API_MINOR 0u
#define AGES_EPHEM_STATE_SCHEMA 1u

/* Limits (also answered by desc->query with the lower-case names). */
#define AGES_EPHEM_MAX_INSTANCES 16u   /* "max_instances" */
#define AGES_EPHEM_MAX_CHANNELS 256u   /* "max_channels", per instance */
#define AGES_EPHEM_MAX_MODIFIERS 64u   /* "max_modifiers", per instance */
#define AGES_EPHEM_MAX_OVERRIDES 32u   /* "max_overrides", per modifier */
#define AGES_EPHEM_MAX_KEYS 1024u      /* "max_keys", per channel */

/* System result codes. */
#define AGES_EPHEM_ERR_DATE (-100)     /* not a calendar date, or outside years 1 .. 9999 */

AGES_DEFINE_HANDLE(ages_ephem);

/* ---- enums --------------------------------------------------------------- */
#define AGES_EPHEM_BODY_SUN     0
#define AGES_EPHEM_BODY_MOON    1
#define AGES_EPHEM_BODY_MERCURY 2
#define AGES_EPHEM_BODY_VENUS   3
#define AGES_EPHEM_BODY_MARS    4
#define AGES_EPHEM_BODY_JUPITER 5
#define AGES_EPHEM_BODY_SATURN  6
#define AGES_EPHEM_BODY_URANUS  7
#define AGES_EPHEM_BODY_NEPTUNE 8
#define AGES_EPHEM_BODY_COUNT   9

#define AGES_EPHEM_SOLVER_FULL 0 /* VSOP87, precession, nutation, aberration */
#define AGES_EPHEM_SOLVER_FAST 1 /* NOAA solar calculator (sun only; others stay VSOP87) */

/* VSOP87 truncation levels, 0 = every term. */
#define AGES_EPHEM_ACCURACY_FULL  0
#define AGES_EPHEM_ACCURACY_MILLI 7
#define AGES_EPHEM_ACCURACY_PICO  10

#define AGES_EPHEM_DST_NONE      0
#define AGES_EPHEM_DST_AUTOMATIC 1 /* hemisphere from the sign of the latitude */
#define AGES_EPHEM_DST_NORTHERN  2
#define AGES_EPHEM_DST_SOUTHERN  3

#define AGES_EPHEM_RULE_NTH_WEEKDAY  0
#define AGES_EPHEM_RULE_LAST_WEEKDAY 1
#define AGES_EPHEM_RULE_FIXED_DATE   2

#define AGES_EPHEM_CLOCK_RUN          1u /* advance() moves time_hours */
#define AGES_EPHEM_CLOCK_ADVANCE_DATE 2u /* passing midnight moves the date */
#define AGES_EPHEM_CLOCK_STATIC_TIME  4u /* evaluate at static_time_hours */

#define AGES_EPHEM_OBSERVER_GEOCENTRIC 1u /* observer at the Earth's centre */

#define AGES_EPHEM_MOON_MANUAL_AGE    1u /* use moon.age for phase and light */
#define AGES_EPHEM_MOON_MANUAL_OFFSET 2u /* place the moon at an offset from the sun */

#define AGES_EPHEM_BODY_ABOVE_HORIZON 1u /* ages_ephem_body_state.flags */

#define AGES_EPHEM_EVENTS_ALWAYS_UP   1u /* polar day: no sunrise or sunset */
#define AGES_EPHEM_EVENTS_ALWAYS_DOWN 2u /* polar night */

#define AGES_EPHEM_CHANNEL_KEYS      0
#define AGES_EPHEM_CHANNEL_SINE      1
#define AGES_EPHEM_CHANNEL_SUN_ANGLE 2 /* linear pi/2 .. 5*pi/2 over the day */

#define AGES_EPHEM_INTERP_STEP    0
#define AGES_EPHEM_INTERP_LINEAR  1
#define AGES_EPHEM_INTERP_HERMITE 2

#define AGES_EPHEM_MODIFIER_GLOBAL 0 /* weight 1 while enabled */
#define AGES_EPHEM_MODIFIER_VOLUME 1 /* weight from the signed distance */
#define AGES_EPHEM_MODIFIER_TIME   2 /* inside: ramps to 1 over blend_time_s; outside: to 0 */

#define AGES_EPHEM_MODIFIER_STATIC_TIME 1u /* ages_ephem_modifier_desc.flags */

/* ---- structs ------------------------------------------------------------- */
typedef struct ages_ephem_date {
    int32_t year, month, day;     /* month 1..12, day 1..31 */
    int32_t hour, minute;
    int32_t _pad0;
    double second;
} ages_ephem_date;
AGES_ASSERT_SIZE(ages_ephem_date, 32);

typedef struct ages_ephem_desc {
    uint32_t size; uint32_t version;   /* 1 */
    int32_t sun_solver;                /* AGES_EPHEM_SOLVER_* (default FULL) */
    int32_t accuracy_earth;            /* Earth, Earth-Moon barycentre (default FULL) */
    int32_t accuracy_planets;          /* default MILLI */
    uint32_t flags;                    /* 0 */
    double leap_seconds_override;      /* TAI - UTC in seconds; 0 = built-in table */
} ages_ephem_desc;
AGES_ASSERT_SIZE(ages_ephem_desc, 32);

typedef struct ages_ephem_observer {
    uint32_t size; uint32_t version;   /* 1 */
    double latitude_rad;
    double longitude_rad;
    double altitude_m;
    double utc_offset_hours;           /* standard time zone, without daylight saving */
    double north_offset_rad;
    uint32_t flags;                    /* AGES_EPHEM_OBSERVER_* */
    uint32_t _pad0;
} ages_ephem_observer;
AGES_ASSERT_SIZE(ages_ephem_observer, 56);

typedef struct ages_ephem_clock {
    uint32_t size; uint32_t version;   /* 1 */
    double day_length_hours;           /* game hours per day, > 0 */
    double time_per_cycle_s;           /* real seconds per day, >= 1 */
    double initial_time_hours;
    double time_hours;                 /* current, [0, day_length_hours) */
    double static_time_hours;          /* used with AGES_EPHEM_CLOCK_STATIC_TIME */
    uint32_t flags;                    /* AGES_EPHEM_CLOCK_* */
    uint32_t _pad0;
} ages_ephem_clock;
AGES_ASSERT_SIZE(ages_ephem_clock, 56);

typedef struct ages_ephem_dst_rule {
    int32_t kind;                      /* AGES_EPHEM_RULE_* */
    int32_t nth;                       /* 1..5, NTH_WEEKDAY */
    int32_t weekday;                   /* 0 = Monday .. 6 = Sunday */
    int32_t day_of_month;              /* 1..31, FIXED_DATE */
    int32_t month;                     /* 1..12 */
    int32_t _pad0;
} ages_ephem_dst_rule;
AGES_ASSERT_SIZE(ages_ephem_dst_rule, 24);

typedef struct ages_ephem_dst {
    uint32_t size; uint32_t version;   /* 1 */
    int32_t mode;                      /* AGES_EPHEM_DST_* */
    int32_t switch_hour;               /* local hour of the change, 0..23 */
    ages_ephem_dst_rule start;
    ages_ephem_dst_rule end;
} ages_ephem_dst;
AGES_ASSERT_SIZE(ages_ephem_dst, 64);

typedef struct ages_ephem_moon {
    uint32_t size; uint32_t version;   /* 1 */
    uint32_t flags;                    /* AGES_EPHEM_MOON_* */
    uint32_t _pad0;
    double age;                        /* [0,1): 0 new, 0.5 full */
    double ra_offset_rad;
    double dec_offset_rad;
} ages_ephem_moon;
AGES_ASSERT_SIZE(ages_ephem_moon, 40);

typedef struct ages_ephem_body_state {
    int32_t body;                      /* AGES_EPHEM_BODY_* */
    uint32_t flags;                    /* AGES_EPHEM_BODY_ABOVE_HORIZON */
    double ra_rad;                     /* of date, as seen by the observer */
    double dec_rad;
    double azimuth_rad;
    double elevation_rad;              /* geometric */
    double elevation_refracted_rad;    /* with atmospheric refraction */
    double distance_au;                /* 0 for the sun with the FAST solver */
    double magnitude;
    double phase_angle_rad;
    double illuminated_fraction;       /* 1 for the sun */
    double age;                        /* moon only */
    ages_vec3 direction;               /* host space, uses elevation_refracted_rad */
    float angular_radius_rad;
} ages_ephem_body_state;
AGES_ASSERT_SIZE(ages_ephem_body_state, 104);

typedef struct ages_ephem_frame {
    uint32_t size; uint32_t version;   /* 1 */
    double julian_date_utc;
    double julian_date_tt;
    double gmst_rad;
    double gast_rad;
    double time_hours;                 /* clock time used, after static time */
    double apparent_time_hours;        /* after the interpolation curve */
    ages_ephem_date local_date;
    int32_t is_dst;
    uint32_t flags;                    /* 0 */
    ages_ephem_body_state sun;
    ages_ephem_body_state moon;
    /* Host-space images of the equatorial axes of date: x = RA 0, y = RA 6 h,
     * z = north celestial pole. A star direction e (stars_transform) is at
     * e.x*star_x + e.y*star_y + e.z*star_z. Not a quaternion: the mapping may
     * contain a reflection. */
    ages_vec3 star_x;
    ages_vec3 star_y;
    ages_vec3 star_z;
    float sun_visibility;              /* 0 below the horizon .. 1, smooth over the disc */
    float moon_visibility;
    float moon_light_scale;            /* illuminated_fraction * moon_visibility */
} ages_ephem_frame;
AGES_ASSERT_SIZE(ages_ephem_frame, 352);

typedef struct ages_ephem_events {
    uint32_t size; uint32_t version;   /* 1 */
    double sunrise_hours;              /* local civil time */
    double solar_noon_hours;
    double sunset_hours;
    uint32_t flags;                    /* AGES_EPHEM_EVENTS_* */
    uint32_t _pad0;
} ages_ephem_events;
AGES_ASSERT_SIZE(ages_ephem_events, 40);

typedef struct ages_ephem_key {
    float time_hours;
    float value;
    float in_tangent;                  /* value per hour, HERMITE only */
    float out_tangent;
} ages_ephem_key;
AGES_ASSERT_SIZE(ages_ephem_key, 16);

typedef struct ages_ephem_channel_desc {
    uint32_t size; uint32_t version;   /* 1 */
    uint32_t id;                       /* ages_name_id of the channel name */
    int32_t kind;                      /* AGES_EPHEM_CHANNEL_* */
    int32_t interp;                    /* AGES_EPHEM_INTERP_* */
    uint32_t flags;                    /* 0 */
    float amplitude;                   /* SINE: amplitude * sin(2 pi frequency (t - phase)) + shift, */
    float frequency;                   /* t = time of day / day length */
    float phase_shift;
    float vertical_shift;
    ages_cview keys;                   /* ages_ephem_key[], ascending time; copied */
} ages_ephem_channel_desc;
AGES_ASSERT_SIZE(ages_ephem_channel_desc, 64);

typedef struct ages_ephem_override {
    uint32_t channel;                  /* channel id */
    float value;
} ages_ephem_override;
AGES_ASSERT_SIZE(ages_ephem_override, 8);

typedef struct ages_ephem_modifier_desc {
    uint32_t size; uint32_t version;   /* 1 */
    uint32_t id;                       /* host-chosen, non-zero */
    int32_t priority;                  /* higher wins */
    int32_t mode;                      /* AGES_EPHEM_MODIFIER_* */
    uint32_t flags;                    /* AGES_EPHEM_MODIFIER_STATIC_TIME */
    float blend_distance;              /* host units, VOLUME */
    float blend_time_s;                /* 0 = no ramp */
    float static_time_hours;
    uint32_t _pad0;
    ages_cview overrides;              /* ages_ephem_override[]; copied */
} ages_ephem_modifier_desc;
AGES_ASSERT_SIZE(ages_ephem_modifier_desc, 64);

typedef struct ages_ephem_modifier_input {
    uint32_t id;
    uint32_t enabled;
    float signed_distance;             /* host units, negative inside the volume */
    float _pad0;
} ages_ephem_modifier_input;
AGES_ASSERT_SIZE(ages_ephem_modifier_input, 16);

typedef struct ages_ephem_star_in {
    float ra_rad;                      /* J2000 */
    float dec_rad;                     /* J2000 */
    float magnitude;
    float color_bv;                    /* B-V colour index */
} ages_ephem_star_in;
AGES_ASSERT_SIZE(ages_ephem_star_in, 16);

typedef struct ages_ephem_star_out {
    ages_vec3 dir;                     /* unit vector in the equatorial frame of date */
    float magnitude;
    float r, g, b;                     /* linear Rec.709 */
    float brightness;                  /* 10^(-0.4 * magnitude) */
} ages_ephem_star_out;
AGES_ASSERT_SIZE(ages_ephem_star_out, 32);

/* ---- function table ------------------------------------------------------ */
typedef struct ages_ephem_api {
    uint32_t size; uint32_t version; /* sizeof(ages_ephem_api), AGES_EPHEM_API_MINOR */

    /* ANY: fill defaults (FULL solver; Greenwich equator, UTC; 24 h day in 1200 s
     * starting at 09:00, running; US daylight saving rules, mode NONE). */
    ages_result (AGES_CALL *default_desc)(ages_plugin_ctx* ctx, ages_ephem_desc* out);
    ages_result (AGES_CALL *default_observer)(ages_plugin_ctx* ctx, ages_ephem_observer* out);
    ages_result (AGES_CALL *default_clock)(ages_plugin_ctx* ctx, ages_ephem_clock* out);
    ages_result (AGES_CALL *default_dst)(ages_plugin_ctx* ctx, ages_ephem_dst* out);

    /* ANY: pure astronomy. */
    ages_result (AGES_CALL *julian_from_utc)(ages_plugin_ctx* ctx, const ages_ephem_date* utc, double* out_julian_date);
    ages_result (AGES_CALL *utc_from_julian)(ages_plugin_ctx* ctx, double julian_date, ages_ephem_date* out_utc);
    ages_result (AGES_CALL *sidereal_time)(ages_plugin_ctx* ctx, double julian_date, double* out_gmst_rad, double* out_gast_rad);
    /* ANY: `count` bodies (AGES_EPHEM_BODY_*) for one observer and instant, default accuracy. */
    ages_result (AGES_CALL *bodies_at)(ages_plugin_ctx* ctx, double julian_date_utc, const ages_ephem_observer* observer,
                                       const int32_t* bodies, uint32_t count, ages_ephem_body_state* out_states);
    /* ANY: sunrise, noon, sunset on a local date (NOAA calculator). */
    ages_result (AGES_CALL *sun_events)(ages_plugin_ctx* ctx, const ages_ephem_date* local_date,
                                        const ages_ephem_observer* observer, const ages_ephem_dst* dst,
                                        ages_ephem_events* out);
    ages_result (AGES_CALL *is_dst)(ages_plugin_ctx* ctx, const ages_ephem_dst* dst, const ages_ephem_date* local_date,
                                    double latitude_rad, int32_t* out_is_dst);
    /* ANY: linear Rec.709 colour of a B-V colour index. out_rgb has 3 floats. */
    ages_result (AGES_CALL *star_color)(ages_plugin_ctx* ctx, float color_bv, float* out_rgb);
    /* RANGE: precess J2000 catalogue positions to the date and colour them.
     * `in` and `out` are the whole arrays; the call handles [begin, end). */
    ages_result (AGES_CALL *stars_transform)(ages_plugin_ctx* ctx, double julian_date_utc, const ages_ephem_star_in* in,
                                             ages_ephem_star_out* out, uint32_t begin, uint32_t end);

    /* MAIN. desc may be null (defaults). */
    ages_result (AGES_CALL *create)(ages_plugin_ctx* ctx, const ages_ephem_desc* desc, ages_ephem* out_ephem);
    ages_result (AGES_CALL *destroy)(ages_plugin_ctx* ctx, ages_ephem ephem);
    /* MAIN: values are validated and clamped; NaN is AGES_ERR_INVALID_ARG. */
    ages_result (AGES_CALL *set_desc)(ages_plugin_ctx* ctx, ages_ephem ephem, const ages_ephem_desc* desc);
    ages_result (AGES_CALL *set_observer)(ages_plugin_ctx* ctx, ages_ephem ephem, const ages_ephem_observer* observer);
    ages_result (AGES_CALL *set_date)(ages_plugin_ctx* ctx, ages_ephem ephem, const ages_ephem_date* local_date);
    ages_result (AGES_CALL *set_clock)(ages_plugin_ctx* ctx, ages_ephem ephem, const ages_ephem_clock* clock);
    ages_result (AGES_CALL *set_dst)(ages_plugin_ctx* ctx, ages_ephem ephem, const ages_ephem_dst* dst);
    ages_result (AGES_CALL *set_moon)(ages_plugin_ctx* ctx, ages_ephem ephem, const ages_ephem_moon* moon);
    /* MAIN: apparent time = curve(time of day); count 0 removes the curve. */
    ages_result (AGES_CALL *set_time_curve)(ages_plugin_ctx* ctx, ages_ephem ephem, const ages_ephem_key* keys,
                                            uint32_t count, int32_t interp);

    /* READ */
    ages_result (AGES_CALL *get_observer)(ages_plugin_ctx* ctx, ages_ephem ephem, ages_ephem_observer* out);
    ages_result (AGES_CALL *get_date)(ages_plugin_ctx* ctx, ages_ephem ephem, ages_ephem_date* out_local_date);
    ages_result (AGES_CALL *get_clock)(ages_plugin_ctx* ctx, ages_ephem ephem, ages_ephem_clock* out);

    /* MAIN: add or replace by id. */
    ages_result (AGES_CALL *channel_set)(ages_plugin_ctx* ctx, ages_ephem ephem, const ages_ephem_channel_desc* desc);
    ages_result (AGES_CALL *channel_remove)(ages_plugin_ctx* ctx, ages_ephem ephem, uint32_t channel_id);
    ages_result (AGES_CALL *modifier_set)(ages_plugin_ctx* ctx, ages_ephem ephem, const ages_ephem_modifier_desc* desc);
    ages_result (AGES_CALL *modifier_remove)(ages_plugin_ctx* ctx, ages_ephem ephem, uint32_t modifier_id);
    /* MAIN: distances and enable bits for this frame; unknown ids are skipped. */
    ages_result (AGES_CALL *modifiers_update)(ages_plugin_ctx* ctx, ages_ephem ephem,
                                              const ages_ephem_modifier_input* inputs, uint32_t count);

    /* MAIN: move the clock by dt_s real seconds (>= 0), step modifier ramps and
     * static-time blending. */
    ages_result (AGES_CALL *advance)(ages_plugin_ctx* ctx, ages_ephem ephem, double dt_s);
    /* MAIN (it keeps a per-instance cache). Changes no observable state. */
    ages_result (AGES_CALL *evaluate)(ages_plugin_ctx* ctx, ages_ephem ephem, ages_ephem_frame* out);
    /* READ: channel values at the current apparent time with modifiers applied.
     * Unknown ids give 0 and clear the matching bit of out_found (may be null;
     * one byte per id). */
    ages_result (AGES_CALL *sample_channels)(ages_plugin_ctx* ctx, ages_ephem ephem, const uint32_t* ids,
                                             uint32_t count, float* out_values, uint8_t* out_found);
    /* READ: blend weight of each modifier id in [0,1]; unknown ids give 0. */
    ages_result (AGES_CALL *modifier_weights)(ages_plugin_ctx* ctx, ages_ephem ephem, const uint32_t* ids,
                                              uint32_t count, float* out_weights);
} ages_ephem_api;

AGES_END_C

#endif /* AGES_EPHEM_H */
