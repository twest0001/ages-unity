// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/CelestialVault/Source/CelestialVault/Private/DaylightSavings.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Daylight saving rules. Changed: in the southern hemisphere the period that
// began the previous year is also tested (the original reports January in Sydney
// as standard time).

#include "ages/epic/ages_ephem_epic.h"

int32_t ages_ephem_epic_weekday(int32_t year, int32_t month, int32_t day)
{
    // Sakamoto's algorithm (0 = Sunday), remapped to 0 = Monday.
    static const int32_t month_table[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (month < 3) {
        year -= 1;
    }
    const int32_t sunday_based = (year + year / 4 - year / 100 + year / 400 + month_table[month - 1] + day) % 7;
    return (sunday_based + 6) % 7;
}

int32_t ages_ephem_epic_days_in_month(int32_t year, int32_t month)
{
    static const int32_t days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    const int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return days[month - 1] + (month == 2 && leap ? 1 : 0);
}

static int32_t clamp_month(int32_t month) { return month < 1 ? 1 : (month > 12 ? 12 : month); }

int32_t ages_ephem_epic_rule_day(const ephem_epic_dst_rule* rule, int32_t year)
{
    const int32_t month = clamp_month(rule->month);
    const int32_t last = ages_ephem_epic_days_in_month(year, month);
    if (rule->kind == 0) { // nth weekday
        if (rule->nth <= 0) {
            return 0;
        }
        const int32_t offset = (rule->weekday - ages_ephem_epic_weekday(year, month, 1) + 7) % 7;
        const int32_t day = 1 + offset + 7 * (rule->nth - 1);
        return day > last ? 0 : day;
    }
    if (rule->kind == 1) { // last weekday
        const int32_t back = (ages_ephem_epic_weekday(year, month, last) - rule->weekday + 7) % 7;
        return last - back;
    }
    if (rule->kind == 2) { // fixed date
        return rule->day_of_month < 1 ? 1 : (rule->day_of_month > last ? last : rule->day_of_month);
    }
    return 0;
}

// A sortable key: the instants compared all use the same civil-time scale.
static double instant_key(int32_t year, int32_t month, int32_t day, double hours)
{
    return year * 1000000.0 + month * 10000.0 + day * 100.0 + hours;
}

static int in_period(const ephem_epic_dst_rule* start, const ephem_epic_dst_rule* end, int32_t start_year,
                     int32_t end_year, int32_t switch_hour, double now)
{
    const int32_t start_day = ages_ephem_epic_rule_day(start, start_year);
    const int32_t end_day = ages_ephem_epic_rule_day(end, end_year);
    if (start_day == 0 || end_day == 0) {
        return 0;
    }
    const double from = instant_key(start_year, clamp_month(start->month), start_day, switch_hour);
    const double to = instant_key(end_year, clamp_month(end->month), end_day, switch_hour);
    return now >= from && now <= to;
}

int32_t ages_ephem_epic_is_dst(int32_t mode, double latitude_deg, const ephem_epic_dst_rule* start,
                               const ephem_epic_dst_rule* end, int32_t switch_hour, const ephem_epic_datetime* local)
{
    if (mode == 0) {
        return 0;
    }
    const int southern = mode == 3 || (mode == 1 && latitude_deg < 0.0);
    const double now = instant_key(local->year, local->month, local->day,
                                   local->hour + local->minute / 60.0 + local->second / 3600.0);
    if (!southern) {
        return in_period(start, end, local->year, local->year, switch_hour, now);
    }
    return in_period(start, end, local->year, local->year + 1, switch_hour, now)
           || in_period(start, end, local->year - 1, local->year, switch_hour, now);
}
