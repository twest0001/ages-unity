// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/CelestialVault/Source/CelestialVault (CelestialMaths, VSOP87, DaylightSavings),
//           Engine/Plugins/Runtime/SunPosition/Source/SunPosition (SunPosition),
//           Engine/Plugins/Experimental/DaySequence/Source/DaySequence (DaySequenceActor, DaySequenceStaticTime,
//           DaySequenceModifierComponent, ProceduralSequences)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// C declarations of the ported algorithms. Pure functions of their arguments (the
// blend state is passed in), no allocation, no globals. Units here follow the
// original (degrees, hours, AU); the callers in src/ convert to the ABI's radians.
//
// Vectors are double[3] in right-handed frames (VSOP87 ecliptic J2000, FK5 J2000,
// ECEF). Matrices are double[9], row-major, in the original's ROW-VECTOR
// convention: transform = v * M, inverse transform = v * transpose(M).
#ifndef AGES_EPHEM_EPIC_H
#define AGES_EPHEM_EPIC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---- time (ephem_time.c) --------------------------------------------------
typedef struct ephem_epic_datetime {
    int32_t year, month, day, hour, minute;
    double second;
} ephem_epic_datetime;

double ages_ephem_epic_julian_from_utc(const ephem_epic_datetime* utc);
void   ages_ephem_epic_utc_from_julian(double julian_date, ephem_epic_datetime* out);
double ages_ephem_epic_julian_centuries(double julian_date);
double ages_ephem_epic_mod_positive(double value, double modulo);
double ages_ephem_epic_leap_seconds(double julian_date);
// override_s != 0 replaces the table.
double ages_ephem_epic_julian_tt(double julian_date_utc, double override_s);
double ages_ephem_epic_vsop_time(double julian_date_utc, double override_s);
double ages_ephem_epic_earth_rotation_angle_deg(double julian_date);
double ages_ephem_epic_gmst_deg(double julian_date);
double ages_ephem_epic_gast_deg(double julian_date);

// ---- VSOP87 (ephem_vsop87.c; the only file that includes tables/) ---------
#define EPHEM_EPIC_VSOP_MERCURY 0
#define EPHEM_EPIC_VSOP_VENUS   1
#define EPHEM_EPIC_VSOP_EARTH   2
#define EPHEM_EPIC_VSOP_EMB     3
#define EPHEM_EPIC_VSOP_MARS    4
#define EPHEM_EPIC_VSOP_JUPITER 5
#define EPHEM_EPIC_VSOP_SATURN  6
#define EPHEM_EPIC_VSOP_URANUS  7
#define EPHEM_EPIC_VSOP_NEPTUNE 8
#define EPHEM_EPIC_VSOP_MOON    9  // derived from EARTH and EMB
#define EPHEM_EPIC_VSOP_SUN     10 // the origin

// t = Julian millennia of TT since J2000; accuracy 0 (full) .. 10. AU and AU/day.
// out_velocity may be null.
void ages_ephem_epic_vsop87(int32_t vsop_body, double t, int32_t accuracy, double out_location[3],
                            double out_velocity[3]);

// ---- positions (ephem_astro.c) --------------------------------------------
void ages_ephem_epic_nutation_2000b(double julian_centuries, double* out_dpsi_deg, double* out_deps_deg);
double ages_ephem_epic_equation_of_equinoxes_deg(double julian_date);
void ages_ephem_epic_precession_matrix(double julian_date_tt, double out_m[9]);
void ages_ephem_epic_nutation_matrix(double julian_date_tt, double out_m[9]);
void ages_ephem_epic_ecliptic_to_fk5(const double in[3], double out[3]);
void ages_ephem_epic_aberration(const double target_au[3], const double earth_velocity_au_day[3], double out_au[3]);
void ages_ephem_epic_geodetic_to_ecef_au(double latitude_deg, double longitude_deg, double altitude_m, double out_au[3]);
void ages_ephem_epic_xyz_to_radec(const double xyz[3], double* out_ra_deg, double* out_dec_deg, double* out_radius);

typedef struct ephem_epic_earth_state {
    double location_vsop[3];
    double location_fk5[3];  // heliocentric
    double velocity_fk5[3];  // AU/day
} ephem_epic_earth_state;

void ages_ephem_epic_earth_state_at(double julian_date_utc, double leap_override_s, int32_t accuracy,
                                    ephem_epic_earth_state* out);

typedef struct ephem_epic_query {
    double julian_date_utc;
    double leap_override_s;
    double latitude_deg, longitude_deg, altitude_m;
    int32_t geocentric;
    int32_t ignore_light_time; // used for the moon
    int32_t accuracy;          // of the target body
} ephem_epic_query;

typedef struct ephem_epic_coords {
    double ra_j2000_deg, dec_j2000_deg;           // topocentric, astrometric
    double ra_deg, dec_deg;                       // topocentric, of date
    double ra_geocentric_deg, dec_geocentric_deg; // of date
    double distance_earth_au, distance_sun_au, distance_earth_sun_au;
} ephem_epic_coords;

void ages_ephem_epic_body_coords(int32_t vsop_body, const ephem_epic_query* query,
                                 const ephem_epic_earth_state* earth, ephem_epic_coords* out);
// Apparent magnitude; also writes the phase angle (degrees, 0 for the sun).
double ages_ephem_epic_magnitude(int32_t vsop_body, double distance_sun_au, double distance_earth_au,
                                 double distance_earth_sun_au, double* out_phase_angle_deg);
double ages_ephem_epic_moon_age(double julian_date_utc); // [0,1)
double ages_ephem_epic_illuminated_fraction(double age);

// ---- star colour (ephem_color.c) ------------------------------------------
// Linear Rec.709 of a B-V colour index, at luminance 1 (channels may exceed 1).
void ages_ephem_epic_bv_color(float bv, float out_rgb[3]);

// ---- NOAA solar calculator (ephem_sun_noaa.c) -----------------------------
typedef struct ephem_epic_sun_fast {
    double elevation_deg;           // plain elevation (the original adds 180)
    double elevation_refracted_deg;
    double azimuth_deg;             // from north towards east
    double declination_deg;
    double equation_of_time_min;
    double sunrise_hours, solar_noon_hours, sunset_hours; // local civil time
    int32_t polar;                  // 0, 1 = always up, 2 = always down
} ephem_epic_sun_fast;

void ages_ephem_epic_sun_fast_at(double latitude_deg, double longitude_deg, double utc_offset_hours, int32_t is_dst,
                                 int32_t year, int32_t month, int32_t day, double seconds_of_day,
                                 ephem_epic_sun_fast* out);

// ---- daylight saving (ephem_dst.c) ----------------------------------------
typedef struct ephem_epic_dst_rule {
    int32_t kind, nth, weekday, day_of_month, month; // values as in ages_ephem.h
} ephem_epic_dst_rule;

int32_t ages_ephem_epic_weekday(int32_t year, int32_t month, int32_t day); // 0 = Monday
int32_t ages_ephem_epic_days_in_month(int32_t year, int32_t month);
// Day of month of the rule in `year`, or 0 if there is none.
int32_t ages_ephem_epic_rule_day(const ephem_epic_dst_rule* rule, int32_t year);
// mode as AGES_EPHEM_DST_*. local->hour/minute/second take part in the comparison.
int32_t ages_ephem_epic_is_dst(int32_t mode, double latitude_deg, const ephem_epic_dst_rule* start,
                               const ephem_epic_dst_rule* end, int32_t switch_hour, const ephem_epic_datetime* local);

// ---- day cycle (ephem_daycycle.c) -----------------------------------------
// Returns the new time of day in [0, day_length); *out_days receives the number of
// midnights passed (>= 0).
double ages_ephem_epic_clock_advance(double time_hours, double day_length_hours, double time_per_cycle_s, double dt_s,
                                     int32_t* out_days);
double ages_ephem_epic_wrap_time(double hours, double day_length_hours);

// Volume mode: clamp(-distance / blend_distance, 0, 1) inside, 0 outside.
float ages_ephem_epic_volume_weight(float signed_distance, float blend_distance);

typedef struct ephem_epic_ramp {
    float start_weight, target_weight, weight;
    float elapsed_s;
} ephem_epic_ramp;

// One step of the timed blend towards `wanted`. timed_mode ramps at a constant
// rate towards 0 or 1 (AGES_EPHEM_MODIFIER_TIME); otherwise the ramp restarts
// whenever `wanted` changes. blend_time_s <= 0 jumps.
float ages_ephem_epic_ramp_step(ephem_epic_ramp* ramp, float wanted, float blend_time_s, float dt_s, int32_t timed_mode);

typedef struct ephem_epic_time_vote {
    int32_t priority;
    float weight;      // 0 = inactive
    float time_hours;
} ephem_epic_time_vote;

typedef struct ephem_epic_time_blend { // persistent, zero-initialised
    float last_delta;
    int32_t last_direction; // 0 = unset, else +1 or -1
    int32_t offset;         // -1, 0 or 1 days
} ephem_epic_time_blend;

// votes must be sorted by priority, highest first. Votes of equal priority are
// averaged. Returns the blended time of day; updates `state`.
float ages_ephem_epic_static_time(const ephem_epic_time_vote* votes, uint32_t count, float initial_time_hours,
                                  float day_length_hours, ephem_epic_time_blend* state);

#ifdef __cplusplus
}
#endif

#endif // AGES_EPHEM_EPIC_H
