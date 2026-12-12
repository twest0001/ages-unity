// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/CelestialVault/Source/CelestialVault/Private/CelestialMaths.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Julian dates, time scales and sidereal time. Changed: milliseconds that round
// to 1000 are carried into the next second.

#include <math.h>

#include "ages/epic/ages_ephem_epic.h"

#define EPHEM_PI 3.14159265358979323846

static int32_t floor_for_julian_date(double value)
{
    if (value > 0.0) {
        return (int32_t)floor(value);
    }
    if (value == floor(value)) {
        return (int32_t)value;
    }
    return (int32_t)(floor(value) - 1);
}

double ages_ephem_epic_julian_from_utc(const ephem_epic_datetime* utc)
{
    // https://www.celestialprogramming.com/julian.html
    int32_t year = utc->year;
    int32_t month = utc->month;
    const int32_t day = utc->day;

    const int gregorian = !(year < 1582 || (year == 1582 && (month < 10 || (month == 10 && day < 5))));
    if (month < 3) {
        year = year - 1;
        month = month + 12;
    }
    int32_t b = 0;
    if (gregorian) {
        const int32_t a = floor_for_julian_date(year / 100.0);
        b = 2 - a + floor_for_julian_date(a / 4.0);
    }
    double jd = floor_for_julian_date(365.25 * (year + 4716.0)) + floor_for_julian_date(30.6001 * (month + 1)) + day + b - 1524.5;
    jd += utc->hour / 24.0;
    jd += utc->minute / 24.0 / 60.0;
    jd += utc->second / 24.0 / 60.0 / 60.0;
    return jd;
}

void ages_ephem_epic_utc_from_julian(double julian_date, ephem_epic_datetime* out)
{
    // Meeus, chapter 7. Rounding is applied once, to a millisecond, before the
    // split, so no field can overflow.
    const double rounded = floor((julian_date + 0.5) * 86400000.0 + 0.5) / 86400000.0;
    const int32_t integral = (int32_t)floor(rounded);
    const double fraction = rounded - integral;

    int32_t a = integral;
    if (integral >= 2299161) {
        const int32_t alpha = floor_for_julian_date((integral - 1867216.25) / 36524.25);
        a = integral + 1 + alpha - floor_for_julian_date(alpha / 4.0);
    }
    const int32_t b = a + 1524;
    const int32_t c = floor_for_julian_date((b - 122.1) / 365.25);
    const int32_t d = floor_for_julian_date(365.25 * c);
    const int32_t e = floor_for_julian_date((b - d) / 30.6001);

    const int32_t day = b - d - (int32_t)(30.6001 * e);
    int32_t month = e - 1;
    if (e > 13) {
        month = e - 13;
    }
    int32_t year = c - 4716;
    if (month < 3) {
        year = c - 4715;
    }

    int64_t ms = (int64_t)floor(fraction * 86400000.0 + 0.5);
    if (ms > 86399999) {
        ms = 86399999;
    }
    out->year = year;
    out->month = month;
    out->day = day;
    out->hour = (int32_t)(ms / 3600000);
    out->minute = (int32_t)(ms / 60000 % 60);
    out->second = (double)(ms % 60000) / 1000.0;
}

double ages_ephem_epic_julian_centuries(double julian_date)
{
    return (julian_date - 2451545.0) / 36525.0;
}

double ages_ephem_epic_mod_positive(double value, double modulo)
{
    double result = fmod(value, modulo);
    if (result < 0.0) {
        result += modulo;
    }
    return result;
}

double ages_ephem_epic_leap_seconds(double jd)
{
    // IERS Resolution B1 and tai-utc.dat; update when a leap second is added.
    static const double steps[][2] = {
        { 2457754.5, 37.0 }, { 2457204.5, 36.0 }, { 2456109.5, 35.0 }, { 2454832.5, 34.0 },
        { 2453736.5, 33.0 }, { 2451179.5, 32.0 }, { 2450630.5, 31.0 }, { 2450083.5, 30.0 },
        { 2449534.5, 29.0 }, { 2449169.5, 28.0 }, { 2448804.5, 27.0 }, { 2448257.5, 26.0 },
        { 2447892.5, 25.0 }, { 2447161.5, 24.0 }, { 2446247.5, 23.0 }, { 2445516.5, 22.0 },
        { 2445151.5, 21.0 }, { 2444786.5, 20.0 }, { 2444239.5, 19.0 }, { 2443874.5, 18.0 },
        { 2443509.5, 17.0 }, { 2443144.5, 16.0 }, { 2442778.5, 15.0 }, { 2442413.5, 14.0 },
        { 2442048.5, 13.0 }, { 2441683.5, 12.0 }, { 2441499.5, 11.0 }, { 2441317.5, 10.0 },
    };
    // Before 1972 TAI - UTC drifted: { threshold, base, epoch, rate per day }.
    static const double drift[][4] = {
        { 2439887.5, 4.21317, 2439126.5, 0.002592 },  { 2439126.5, 4.31317, 2439126.5, 0.002592 },
        { 2439004.5, 3.84013, 2438761.5, 0.001296 },  { 2438942.5, 3.74013, 2438761.5, 0.001296 },
        { 2438820.5, 3.64013, 2438761.5, 0.001296 },  { 2438761.5, 3.54013, 2438761.5, 0.001296 },
        { 2438639.5, 3.44013, 2438761.5, 0.001296 },  { 2438486.5, 3.34013, 2438761.5, 0.001296 },
        { 2438395.5, 3.24013, 2438761.5, 0.001296 },  { 2438334.5, 1.945858, 2437665.5, 0.0011232 },
        { 2437665.5, 1.845858, 2437665.5, 0.0011232 }, { 2437512.5, 1.372818, 2437300.5, 0.001296 },
        { 2437300.5, 1.422818, 2437300.5, 0.001296 },
    };
    for (unsigned i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        if (jd > steps[i][0]) {
            return steps[i][1];
        }
    }
    for (unsigned i = 0; i < sizeof(drift) / sizeof(drift[0]); ++i) {
        if (jd > drift[i][0]) {
            return drift[i][1] + (jd - drift[i][2]) * drift[i][3];
        }
    }
    return 0.0;
}

double ages_ephem_epic_julian_tt(double julian_date_utc, double override_s)
{
    const double leap = override_s != 0.0 ? override_s : ages_ephem_epic_leap_seconds(julian_date_utc);
    // TT = TAI + 32.184 s
    return (leap + julian_date_utc * 86400.0 + 32.184) / 86400.0;
}

double ages_ephem_epic_vsop_time(double julian_date_utc, double override_s)
{
    // Julian millennia, not centuries.
    return (ages_ephem_epic_julian_tt(julian_date_utc, override_s) - 2451545.0) / 365250.0;
}

double ages_ephem_epic_earth_rotation_angle_deg(double julian_date)
{
    // Kaplan, USNO Circular 179, eq. 2.11.
    const double du = julian_date - 2451545.0;
    const double fraction = julian_date - trunc(julian_date);
    const double rotations = 0.779057273264 + 0.00273781191135448 * du + fraction;
    return ages_ephem_epic_mod_positive(rotations * 360.0, 360.0);
}

double ages_ephem_epic_gmst_deg(double julian_date)
{
    const double t = ages_ephem_epic_julian_centuries(julian_date);
    const double era = ages_ephem_epic_earth_rotation_angle_deg(julian_date);
    const double gmst = era + (0.014506 + 4612.15739966 * t + 1.39667721 * t * t - 0.00009344 * t * t * t
                               + 0.00001882 * t * t * t * t) / 3600.0;
    return ages_ephem_epic_mod_positive(gmst, 360.0);
}

double ages_ephem_epic_gast_deg(double julian_date)
{
    // GAST = GMST + equation of the equinoxes (aa.usno.navy.mil/faq/GAST).
    return ages_ephem_epic_mod_positive(
        ages_ephem_epic_gmst_deg(julian_date) + ages_ephem_epic_equation_of_equinoxes_deg(julian_date), 360.0);
}
