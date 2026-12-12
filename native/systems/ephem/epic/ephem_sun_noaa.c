// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/SunPosition/Source/SunPosition/Private/SunPosition.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The NOAA solar position calculator. Changed: elevation is reported without the
// original's +180 rotator offset; polar day and night are flagged instead of
// producing NaN; cosine inputs to acos are clamped; the true solar time is
// wrapped into [0, 1440) before the hour angle is taken. The third refraction
// term keeps the original's extra division by 3600 so results match its table.

#include <math.h>

#include "ages/epic/ages_ephem_epic.h"

#define EPHEM_PI 3.14159265358979323846

static double deg2rad(double d) { return d * (EPHEM_PI / 180.0); }
static double rad2deg(double r) { return r * (180.0 / EPHEM_PI); }

static double clamp_unit(double v) { return v > 1.0 ? 1.0 : (v < -1.0 ? -1.0 : v); }

void ages_ephem_epic_sun_fast_at(double latitude_deg, double longitude_deg, double utc_offset_hours, int32_t is_dst,
                                 int32_t year, int32_t month, int32_t day, double seconds_of_day,
                                 ephem_epic_sun_fast* out)
{
    const double offset = utc_offset_hours + (is_dst ? 1.0 : 0.0);
    const double latitude = deg2rad(latitude_deg);

    // Changed: the original takes the Julian date of the local clock reading, which
    // is off by about 0.1 degree ten hours from UTC. The NOAA calculator (and the
    // original's own reference table) uses UT. Before 1582-10-05 this uses the Julian calendar; FDateTime does not.
    ephem_epic_datetime local;
    local.year = year;
    local.month = month;
    local.day = day;
    local.hour = 0;
    local.minute = 0;
    local.second = seconds_of_day;
    const double jc = (ages_ephem_epic_julian_from_utc(&local) - offset / 24.0 - 2451545.0) / 36525.0;

    const double mean_long = fmod(280.46646 + jc * (36000.76983 + jc * 0.0003032), 360.0);
    const double mean_long_rad = deg2rad(mean_long);
    const double mean_anom = deg2rad(357.52911 + jc * (35999.05029 - 0.0001537 * jc));
    const double eccentricity = 0.016708634 - jc * (0.000042037 + 0.0000001267 * jc);
    const double center = sin(mean_anom) * (1.914602 - jc * (0.004817 + 0.000014 * jc))
                          + sin(2.0 * mean_anom) * (0.019993 - 0.000101 * jc) + sin(3.0 * mean_anom) * 0.000289;
    const double true_long = mean_long + center;
    const double apparent_long = deg2rad(true_long - 0.00569 - 0.00478 * sin(deg2rad(125.04 - 1934.136 * jc)));
    const double mean_obliquity =
        23.0 + (26.0 + ((21.448 - jc * (46.815 + jc * (0.00059 - jc * 0.001813)))) / 60.0) / 60.0;
    const double obliquity = deg2rad(mean_obliquity + 0.00256 * cos(deg2rad(125.04 - 1934.136 * jc)));
    const double declination = asin(sin(obliquity) * sin(apparent_long));
    const double y = tan(obliquity / 2.0) * tan(obliquity / 2.0);

    const double equation_of_time = 4.0
        * rad2deg(y * sin(2.0 * mean_long_rad) - 2.0 * eccentricity * sin(mean_anom)
                  + 4.0 * eccentricity * y * sin(mean_anom) * cos(2.0 * mean_long_rad)
                  - 0.5 * y * y * sin(4.0 * mean_long_rad) - 1.25 * eccentricity * eccentricity * sin(2.0 * mean_anom));

    // Sunrise hour angle (centre of the disc 0.833 degrees below the horizon).
    const double rise_cos = cos(deg2rad(90.833)) / (cos(latitude) * cos(declination)) - tan(latitude) * tan(declination);
    out->polar = rise_cos < -1.0 ? 1 : (rise_cos > 1.0 ? 2 : 0);
    const double rise_angle = rad2deg(acos(clamp_unit(rise_cos)));

    const double noon = (720.0 - 4.0 * longitude_deg - equation_of_time + offset * 60.0) / 1440.0;
    out->solar_noon_hours = noon * 24.0;
    out->sunrise_hours = (noon - rise_angle * 4.0 / 1440.0) * 24.0;
    out->sunset_hours = (noon + rise_angle * 4.0 / 1440.0) * 24.0;

    double true_solar = fmod(seconds_of_day / 60.0 + equation_of_time + 4.0 * longitude_deg - 60.0 * offset, 1440.0);
    if (true_solar < 0.0) {
        true_solar += 1440.0;
    }
    const double hour_angle = true_solar / 4.0 - 180.0;

    const double zenith = acos(clamp_unit(sin(latitude) * sin(declination)
                                          + cos(latitude) * cos(declination) * cos(deg2rad(hour_angle))));
    const double elevation = 90.0 - rad2deg(zenith);
    const double tan_elevation = tan(deg2rad(elevation));

    double refraction = 0.0;
    if (elevation <= 85.0) {
        if (elevation > 5.0) {
            refraction = 58.1 / tan_elevation - 0.07 / pow(tan_elevation, 3)
                         + 0.000086 / pow(tan_elevation, 5) / 3600.0;
        } else if (elevation > -0.575) {
            refraction = 1735.0 + elevation * (-518.2 + elevation * (103.4 + elevation * (-12.79 + elevation * 0.711)));
        } else {
            refraction = -20.772 / tan_elevation;
        }
        refraction /= 3600.0;
    }

    double azimuth_base = cos(latitude) * sin(zenith);
    double azimuth = 180.0;
    if (fabs(azimuth_base) > 1e-12) {
        const double tmp =
            rad2deg(acos(clamp_unit(((sin(latitude) * cos(zenith)) - sin(declination)) / azimuth_base)));
        azimuth = hour_angle > 0.0 ? fmod(tmp + 180.0, 360.0) : fmod(540.0 - tmp, 360.0);
    }

    out->elevation_deg = elevation;
    out->elevation_refracted_deg = elevation + refraction;
    out->azimuth_deg = azimuth;
    out->declination_deg = rad2deg(declination);
    out->equation_of_time_min = equation_of_time;
}
