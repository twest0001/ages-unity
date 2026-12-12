// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/SunPosition/Source/SunPosition/Private/SunPosition.cpp (TestCalculator)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The reference rows of the original's calculator test (from NOAA's calculator).
#pragma once

typedef struct ephem_sun_row {
    double latitude_deg, longitude_deg, utc_offset_hours;
    int year, month, day, hour, minute;
    double azimuth_deg, elevation_deg, refracted_deg;
} ephem_sun_row;

static const ephem_sun_row EPHEM_SUN_ROWS[] = {
    { -33, -151, 10, 2017, 12, 21, 0, 0, 126.557, -9.975, -9.942 },
    { -33, -151, 10, 2017, 12, 21, 6, 30, 70.526, 67.682, 67.689 },
    { -33, -151, 10, 2017, 12, 21, 12, 42, 259.318, 28.670, 28.700 },
    { -33, -151, 10, 2017, 4, 30, 0, 0, 93.712, -33.187, -33.178 },
    { -33, -151, 10, 2017, 4, 30, 6, 30, 28.233, 37.537, 37.558 },
    { -33, -151, 10, 2017, 4, 30, 12, 42, 293.350, 7.800, 7.911 },
    { 45, -73, -5, 2017, 12, 21, 0, 0, 6.197, -68.339, -68.337 },
    { 45, -73, -5, 2017, 12, 21, 6, 30, 113.524, -9.733, -9.699 },
    { 45, -73, -5, 2017, 12, 21, 12, 42, 192.659, 20.556, 20.599 },
    { 45, -73, -5, 2017, 7, 1, 0, 0, 1.026, -21.904, -21.889 },
    { 45, -73, -5, 2017, 7, 1, 6, 30, 78.768, 21.932, 21.971 },
    { 45, -73, -5, 2017, 7, 1, 12, 42, 206.978, 66.127, 66.134 },
    { 45, -73, -5, 2018, 9, 1, 5, 0, 74.982, -3.237, -3.135 },
    { 45, -73, -5, 2018, 9, 1, 5, 30, 80.308, 1.937, 2.225 },
};
