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
        public DstRuleKind kind;
        [Range(1, 5)] public int nth;
        public DstWeekday weekday;
        [Range(1, 31)] public int dayOfMonth;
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
        public string name = "channel";
        public DayChannelKind kind;
        [Tooltip("Keys: value over the time of day in hours.")]
        public AnimationCurve curve = AnimationCurve.Linear(0, 0, 24, 1);
        [Tooltip("Sine: amplitude * sin(2 pi * frequency * (t - phase)) + shift, t = time / day length.")]
        public float amplitude = 1, frequency = 1, phase, shift;
    }

    /// <summary>Place, date, clock, daylight saving rules and channels of a day cycle.</summary>
    [CreateAssetMenu(menuName = "AGES/Day Profile", fileName = "DayProfile", order = 210)]
    public sealed class AgesDayProfile : ScriptableObject
    {
        [Header("Place")]
        [Range(-90, 90)] public double latitudeDeg = 45;
        [Range(-180, 180)] public double longitudeDeg;
        public double altitudeM;
        [Range(-14, 14), Tooltip("Standard time zone, without daylight saving.")] public double utcOffsetHours;
        [Range(-180, 180), Tooltip("Turns north away from the world's +Z axis, towards +X.")]
        public double northOffsetDeg;

        [Header("Date")]
        [Range(1, 9999)] public int year = 2026;
        [Range(1, 12)] public int month = 6;
        [Range(1, 31)] public int day = 21;

        [Header("Clock")]
        [Min(0.001f)] public double dayLengthHours = 24;
        [Min(1)] public double realSecondsPerDay = 1200;
        [Min(0)] public double startHour = 9;
        public bool run = true;
        public bool advanceDate = true;

        [Header("Daylight saving")]
        public DstMode daylightSaving;
        public DstRule dstStart = new DstRule
            { kind = DstRuleKind.NthWeekday, nth = 2, weekday = DstWeekday.Sunday, dayOfMonth = 1, month = 3 };
        public DstRule dstEnd = new DstRule
            { kind = DstRuleKind.NthWeekday, nth = 1, weekday = DstWeekday.Sunday, dayOfMonth = 1, month = 11 };
        [Range(0, 23)] public int dstSwitchHour = 2;

        [Header("Solver")]
        public SunSolver sunSolver;

        [Header("Curves")]
        [Tooltip("Apparent time of day over clock time. No keys = no warp.")]
        public AnimationCurve timeCurve = new AnimationCurve();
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
