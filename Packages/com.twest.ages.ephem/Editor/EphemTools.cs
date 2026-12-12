// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the window, inspectors and gizmos: day sampling, city presets, checks.
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Ephem.Editor
{
    /// <summary>Sun and moon over one local day, from the library's pure functions.</summary>
    sealed class DayPath
    {
        public const int Count = 97; // every 15 minutes of a 24 h day
        public readonly Vector3[] Sun = new Vector3[Count], Moon = new Vector3[Count];
        public readonly float[] SunElevation = new float[Count], MoonElevation = new float[Count];

        public unsafe bool Compute(AgesDayProfile p)
        {
            if (p == null || !EphemSystem.TryOpen()) return false;
            var h = EphemSystem.Handle;
            var date = new AgesEphemDate { year = p.year, month = p.month, day = p.day };
            double midnight;
            if (h.Api.julian_from_utc(h.Context, &date, &midnight) < 0) return false;
            var noon = date;
            noon.hour = 12;
            var dst = p.ToDst();
            int summer = 0;
            h.Api.is_dst(h.Context, &dst, &noon, p.latitudeDeg * Math.PI / 180, &summer);
            var observer = p.ToObserver();
            var bodies = stackalloc int[2] { AgesEphemH.AGES_EPHEM_BODY_SUN, AgesEphemH.AGES_EPHEM_BODY_MOON };
            var states = stackalloc AgesEphemBodyState[2];
            for (int i = 0; i < Count; i++)
            {
                double hour = 24.0 * i / (Count - 1);
                double jd = midnight + (hour - p.utcOffsetHours - summer) / 24.0;
                if (h.Api.bodies_at(h.Context, jd, &observer, bodies, 2, states) < 0) return false;
                Sun[i] = AgesEphemWorld.ToVector3(states[0].direction);
                Moon[i] = AgesEphemWorld.ToVector3(states[1].direction);
                SunElevation[i] = (float)(states[0].elevation_refracted_rad * Mathf.Rad2Deg);
                MoonElevation[i] = (float)(states[1].elevation_refracted_rad * Mathf.Rad2Deg);
            }
            return true;
        }
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    readonly struct CityPreset
    {
        public readonly string Name;
        public readonly double Latitude, Longitude, UtcOffset;
        public readonly DstMode Dst;
        readonly bool _european;

        CityPreset(string name, double lat, double lon, double utc, DstMode dst = DstMode.None, bool european = false)
        {
            Name = name;
            Latitude = lat;
            Longitude = lon;
            UtcOffset = utc;
            Dst = dst;
            _european = european;
        }

        public static readonly CityPreset[] All =
        {
            new CityPreset("Reykjavik", 64.15, -21.94, 0),
            new CityPreset("London", 51.51, -0.13, 0, DstMode.Northern, true),
            new CityPreset("Longyearbyen", 78.22, 15.65, 1, DstMode.Northern, true),
            new CityPreset("Cairo", 30.04, 31.24, 2),
            new CityPreset("Tokyo", 35.68, 139.69, 9),
            new CityPreset("Sydney", -33.87, 151.21, 10, DstMode.Southern),
            new CityPreset("Quito", -0.18, -78.47, -5),
            new CityPreset("New York", 40.71, -74.01, -5, DstMode.Northern),
            new CityPreset("San Francisco", 37.77, -122.42, -8, DstMode.Northern),
        };

        public void Apply(AgesDayProfile p)
        {
            Undo.RecordObject(p, "City preset");
            p.latitudeDeg = Latitude;
            p.longitudeDeg = Longitude;
            p.utcOffsetHours = UtcOffset;
            p.daylightSaving = Dst;
            var sunday = DstWeekday.Sunday;
            if (_european)
            {
                p.dstStart = new DstRule { kind = DstRuleKind.LastWeekday, nth = 1, weekday = sunday, dayOfMonth = 1, month = 3 };
                p.dstEnd = new DstRule { kind = DstRuleKind.LastWeekday, nth = 1, weekday = sunday, dayOfMonth = 1, month = 10 };
            }
            else if (Dst == DstMode.Southern)
            {
                p.dstStart = new DstRule { kind = DstRuleKind.NthWeekday, nth = 1, weekday = sunday, dayOfMonth = 1, month = 10 };
                p.dstEnd = new DstRule { kind = DstRuleKind.NthWeekday, nth = 1, weekday = sunday, dayOfMonth = 1, month = 4 };
            }
            else
            {
                p.dstStart = new DstRule { kind = DstRuleKind.NthWeekday, nth = 2, weekday = sunday, dayOfMonth = 1, month = 3 };
                p.dstEnd = new DstRule { kind = DstRuleKind.NthWeekday, nth = 1, weekday = sunday, dayOfMonth = 1, month = 11 };
            }
            p.MarkChanged();
            EditorUtility.SetDirty(p);
        }
    }

    static class EphemChecks
    {
        public static IEnumerable<AgesIssue> World(AgesEphemWorld w)
        {
            if (w == null)
            {
                yield return AgesIssue.Info("No day cycle world in the scene.")
                    .WithFix("Create", () => EphemMenus.CreateDayCycle(null));
                yield break;
            }
            if (EphemSystem.Error != null) yield return AgesIssue.Error(EphemSystem.Error, w);
            if (w.profile == null)
                yield return AgesIssue.Error("No day profile assigned.", w)
                    .WithFix("Create profile", () => EphemMenus.AssignNewProfile(w));
            if (w.sunLight == null)
                yield return AgesIssue.Warning("No sun light assigned.", w)
                    .WithFix("Create sun", () => EphemMenus.AssignNewLight(w, true));
            else if (w.sunLight.shadows == LightShadows.None)
                yield return AgesIssue.Warning("The sun light casts no shadows.", w.sunLight).WithFix("Soft shadows", () =>
                {
                    Undo.RecordObject(w.sunLight, "Sun shadows");
                    w.sunLight.shadows = LightShadows.Soft;
                });
            if (w.moonLight == null)
                yield return AgesIssue.Info("No moon light assigned.", w)
                    .WithFix("Create moon", () => EphemMenus.AssignNewLight(w, false));
            if (AgesEphemWorld.All.Count > 1)
                yield return AgesIssue.Warning("More than one day cycle world is active; unassigned bindings use the first. Delete or disable the extra Day Cycle World objects.", w);
            foreach (var m in AgesDayModifier.All)
                foreach (var issue in Modifier(m))
                    yield return issue;
        }

        public static IEnumerable<AgesIssue> Modifier(AgesDayModifier m)
        {
            if (m.mode != DayModifierMode.Global && m.GetComponent<Collider>() == null)
                yield return AgesIssue.Error($"Modifier '{m.name}' needs a collider for its volume.", m)
                    .WithFix("Add box", () => Undo.AddComponent<BoxCollider>(m.gameObject).isTrigger = true);
        }
    }
}
