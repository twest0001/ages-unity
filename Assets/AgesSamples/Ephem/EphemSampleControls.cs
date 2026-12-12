// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Ephem;
using UnityEngine;

namespace AgesEphemSample
{
    /// <summary>On-screen time of day and speed controls for the day cycle sample.</summary>
    public sealed class EphemSampleControls : MonoBehaviour
    {
        public AgesEphemWorld world;

        void OnGUI()
        {
            if (world == null || !world.IsReady) return;
            var f = world.Frame;
            GUILayout.BeginArea(new Rect(12, 12, 320, 130), GUI.skin.box);
            int minutes = (int)(f.apparent_time_hours * 60);
            GUILayout.Label($"{f.local_date.year}-{f.local_date.month:00}-{f.local_date.day:00}  " +
                            $"{minutes / 60:00}:{minutes % 60:00}{(f.is_dst != 0 ? " DST" : "")}");
            float hour = (float)f.time_hours;
            float picked = GUILayout.HorizontalSlider(hour, 0, 24);
            if (Mathf.Abs(picked - hour) > 0.01f) world.SetTime(picked);
            GUILayout.Label($"Sun elevation {f.sun.elevation_refracted_rad * Mathf.Rad2Deg:F1} deg");
            GUILayout.Label($"Moon lit {f.moon.illuminated_fraction * 100:F0} %");
            GUILayout.EndArea();
        }
    }
}
