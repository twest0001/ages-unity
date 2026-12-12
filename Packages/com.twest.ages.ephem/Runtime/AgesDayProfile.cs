// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Ephem
{
    public enum SunSolver { Full, Fast }
    public enum DstMode { None, Automatic, Northern, Southern }
    public enum DstRuleKind { NthWeekday, LastWeekday, FixedDate }
    public enum DstWeekday { Monday, Tuesday, Wednesday, Thursday, Friday, Saturday, Sunday }
    public enum DayChannelKind { Keys, Sine, SunAngle }

    [Serializable]
    public struct DstRule
    {
        [Tooltip("How the rule picks the day: the nth weekday of the month, the last weekday, or a fixed date.")]
        public DstRuleKind kind;
        [Tooltip("Which occurrence of the weekday in the month, 1 to 5.")]
        [Range(1, 5)] public int nth;
        [Tooltip("Day of the week the rule falls on.")]
        public DstWeekday weekday;
        [Tooltip("Day of the month, for a fixed date rule.")]
        [Range(1, 31)] public int dayOfMonth;
        [Tooltip("Month the rule applies in, 1 to 12.")]
        [Range(1, 12)] public int month;

        internal AgesEphemDstRule ToNative() => new AgesEphemDstRule
        {
            kind = (int)kind, nth = Mathf.Clamp(nth, 1, 5), weekday = (int)weekday,
            day_of_month = Mathf.Clamp(dayOfMonth, 1, 31), month = Mathf.Clamp(month, 1, 12),
        };
    }

    [Serializable]
    public sealed class DayChannel
    {
        [Tooltip("Channel name that bindings and modifiers refer to.")]
        public string name = "channel";
        [Tooltip("How the channel value is made: from curve keys, a sine wave, or the sun's angle.")]
        public DayChannelKind kind;
        [Tooltip("Keys: value over the time of day in hours.")]
        public AnimationCurve curve = AnimationCurve.Linear(0, 0, 24, 1);
        [Tooltip("Sine: amplitude * sin(2 pi * frequency * (t - phase)) + shift, t = time / day length.")]
        public float amplitude = 1, frequency = 1, phase, shift;
    }

    /// <summary>Place, date, clock, daylight saving rules and channels of a day cycle.</summary>
    [CreateAssetMenu(menuName = "AGES/Ephem/Day Profile", fileName = "DayProfile", order = 210)]
    [UnityEngine.Icon("Packages/com.twest.ages.ephem/Editor/Icons/AgesEphemAsset.png")]
    public sealed class AgesDayProfile : ScriptableObject
    {
        [Header("Place")]
        [Tooltip("Latitude of the place in degrees; positive is north.")]
        [Range(-90, 90)] public double latitudeDeg = 45;
        [Tooltip("Longitude of the place in degrees; positive is east.")]
        [Range(-180, 180)] public double longitudeDeg;
        [Tooltip("Height above sea level in meters.")]
        public double altitudeM;
        [Range(-14, 14), Tooltip("Standard time zone, without daylight saving.")] public double utcOffsetHours;
        [Range(-180, 180), Tooltip("Turns north away from the world's +Z axis, towards +X.")]
        public double northOffsetDeg;

        [Header("Date")]
        [Tooltip("Calendar year the cycle starts in.")]
        [Range(1, 9999)] public int year = 2026;
        [Tooltip("Calendar month the cycle starts in, 1 to 12.")]
        [Range(1, 12)] public int month = 6;
        [Tooltip("Day of the month the cycle starts on.")]
        [Range(1, 31)] public int day = 21;

        [Header("Clock")]
        [Tooltip("Length of one day in hours; 24 matches Earth.")]
        [Min(0.001f)] public double dayLengthHours = 24;
        [Tooltip("Real seconds one full day takes to pass; lower makes time run faster.")]
        [Min(1)] public double realSecondsPerDay = 1200;
        [Tooltip("Hour of the day the clock starts at.")]
        [Min(0)] public double startHour = 9;
        [Tooltip("Let the clock advance in play mode; off freezes the time of day.")]
        public bool run = true;
        [Tooltip("Move on to the next calendar date when a day ends.")]
        public bool advanceDate = true;

        [Header("Daylight saving")]
        [Tooltip("How daylight saving is applied: none, automatic, or the northern or southern rules.")]
        public DstMode daylightSaving;
        [Tooltip("Rule for the date and time daylight saving starts.")]
        public DstRule dstStart = new DstRule
            { kind = DstRuleKind.NthWeekday, nth = 2, weekday = DstWeekday.Sunday, dayOfMonth = 1, month = 3 };
        [Tooltip("Rule for the date and time daylight saving ends.")]
        public DstRule dstEnd = new DstRule
            { kind = DstRuleKind.NthWeekday, nth = 1, weekday = DstWeekday.Sunday, dayOfMonth = 1, month = 11 };
        [Tooltip("Hour of the day, 0 to 23, at which the clock changes for daylight saving.")]
        [Range(0, 23)] public int dstSwitchHour = 2;

        [Header("Solver")]
        [Tooltip("How the sun position is calculated: Full is more exact, Fast is cheaper.")]
        public SunSolver sunSolver;

        [Header("Curves")]
        [Tooltip("Apparent time of day over clock time. No keys = no warp.")]
        public AnimationCurve timeCurve = new AnimationCurve();
        [Tooltip("Named values that change over the day, for bindings and modifiers.")]
        public List<DayChannel> channels = new List<DayChannel>();

        /// <summary>Changes whenever the asset is edited; worlds upload it again.</summary>
        public int Version { get; private set; } = 1;

        public void MarkChanged() => Version++;

        void OnValidate()
        {
            day = Mathf.Clamp(day, 1, DateTime.DaysInMonth(Mathf.Clamp(year, 1, 9999), Mathf.Clamp(month, 1, 12)));
            MarkChanged();
        }

        internal unsafe AgesEphemObserver ToObserver() => new AgesEphemObserver
        {
            size = (uint)sizeof(AgesEphemObserver), version = 1,
            latitude_rad = latitudeDeg * Math.PI / 180, longitude_rad = longitudeDeg * Math.PI / 180,
            altitude_m = altitudeM, utc_offset_hours = utcOffsetHours,
            north_offset_rad = northOffsetDeg * Math.PI / 180,
        };

        internal unsafe AgesEphemDst ToDst() => new AgesEphemDst
        {
            size = (uint)sizeof(AgesEphemDst), version = 1, mode = (int)daylightSaving,
            switch_hour = Mathf.Clamp(dstSwitchHour, 0, 23), start = dstStart.ToNative(), end = dstEnd.ToNative(),
        };

        internal static AgesEphemKey[] ToKeys(AnimationCurve curve)
        {
            int count = curve == null ? 0 : Mathf.Min(curve.length, (int)AgesEphemH.AGES_EPHEM_MAX_KEYS);
            var keys = new AgesEphemKey[count];
            for (int i = 0; i < count; i++)
            {
                Keyframe k = curve[i];
                // Stepped tangents are infinite; the library takes finite values only.
                keys[i] = new AgesEphemKey
                {
                    time_hours = k.time, value = k.value,
                    in_tangent = float.IsInfinity(k.inTangent) ? 0 : k.inTangent,
                    out_tangent = float.IsInfinity(k.outTangent) ? 0 : k.outTangent,
                };
            }
            return keys;
        }
    }
}
