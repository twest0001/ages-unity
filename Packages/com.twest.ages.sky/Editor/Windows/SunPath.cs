// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Sky.Editor
{
    /// <summary>
    /// A simple sun path for the time-of-day slider: an equinox day at a latitude,
    /// +Z north and +X east.
    /// </summary>
    public static class SunPath
    {
        /// <summary>Unit vector toward the sun at <paramref name="hours"/> (0..24).</summary>
        public static Vector3 Direction(float hours, float latitudeDeg)
        {
            float h = (hours - 12f) * 15f * Mathf.Deg2Rad, lat = latitudeDeg * Mathf.Deg2Rad;
            return new Vector3(-Mathf.Sin(h), Mathf.Cos(lat) * Mathf.Cos(h), -Mathf.Sin(lat) * Mathf.Cos(h)).normalized;
        }

        public static Quaternion LightRotation(float hours, float latitudeDeg) =>
            Quaternion.LookRotation(-Direction(hours, latitudeDeg));

        /// <summary>The time on this path closest to a direction.</summary>
        public static float Hours(Vector3 toSun)
        {
            float h = Mathf.Atan2(-toSun.x, toSun.y / Mathf.Max(Mathf.Cos(45f * Mathf.Deg2Rad), 0.1f)) * Mathf.Rad2Deg;
            return Mathf.Repeat(12f + h / 15f, 24f);
        }
    }
}
