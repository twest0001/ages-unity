// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Looks
{
    /// <summary>
    /// Everything a look changes. The numbers multiply or offset what the scene already has, so a look works on
    /// top of any sky and any lighting rig: 1 (or white, or 0) means "leave as authored".
    /// </summary>
    [Serializable]
    public struct LookValues
    {
        [Header("Sun")]
        [Range(0f, 3f), Tooltip("Multiplies the sun's illuminance. 0.2 is a dark storm, 1 leaves it as authored.")]
        public float sunIntensity;
        [Tooltip("Multiplies the sun's color; warm for a low evening sun, cool for a storm.")]
        public Color sunTint;
        [Tooltip("Also set the sun's height and direction for this look (a low evening sun, a high noon sun).")]
        public bool overrideSunAngle;
        [Range(-5f, 90f), AgesUnit("°"), Tooltip("Sun height above the horizon.")]
        public float sunElevationDeg;
        [Range(0f, 360f), AgesUnit("°"), Tooltip("Compass direction of the sun.")]
        public float sunAzimuthDeg;

        [Header("Sky and fog")]
        [Tooltip("Multiplies the sky's brightness and color; above 1 gives a deeper blue.")]
        public Color skyTint;
        [Tooltip("Multiplies the cloud color: dark gray for a storm, orange at dusk.")]
        public Color cloudTint;
        [Range(0f, 8f), Tooltip("Multiplies the fog density: thick fog cuts the view, thin fog opens it.")]
        public float fogDensity;
        [Tooltip("Multiplies the fog color.")]
        public Color fogTint;

        [Header("Exposure and grade")]
        [Range(-4f, 4f), AgesUnit("EV"), Tooltip("Brightens or darkens the picture in stops.")]
        public float exposure;
        [Range(-100f, 100f), Tooltip("Color intensity: negative drains color, positive boosts it.")]
        public float saturation;
        [Range(-100f, 100f), Tooltip("Difference between lights and darks.")]
        public float contrast;
        [Range(-100f, 100f), Tooltip("Color temperature: negative is cooler (blue), positive is warmer (orange).")]
        public float temperature;
        [Tooltip("Multiplies the whole picture's color.")]
        public Color colorFilter;
        [Range(0f, 1f), Tooltip("Darkens the corners of the picture.")]
        public float vignette;
        [Range(0f, 3f), Tooltip("Glow around bright lights: windows, lamps, lightning.")]
        public float bloom;

        /// <summary>Leave everything as authored.</summary>
        public static LookValues Neutral => new LookValues
        {
            sunIntensity = 1f, sunTint = Color.white, overrideSunAngle = false, sunElevationDeg = 45f, sunAzimuthDeg = 150f,
            skyTint = Color.white, cloudTint = Color.white, fogDensity = 1f, fogTint = Color.white,
            exposure = 0f, saturation = 0f, contrast = 0f, temperature = 0f, colorFilter = Color.white, vignette = 0f, bloom = 0f,
        };

        public static LookValues Lerp(in LookValues a, in LookValues b, float t)
        {
            t = Mathf.Clamp01(t);
            return new LookValues
            {
                sunIntensity = Mathf.Lerp(a.sunIntensity, b.sunIntensity, t),
                sunTint = Color.Lerp(a.sunTint, b.sunTint, t),
                overrideSunAngle = t < 0.5f ? a.overrideSunAngle : b.overrideSunAngle,
                sunElevationDeg = Mathf.Lerp(a.sunElevationDeg, b.sunElevationDeg, t),
                sunAzimuthDeg = Mathf.LerpAngle(a.sunAzimuthDeg, b.sunAzimuthDeg, t),
                skyTint = Color.Lerp(a.skyTint, b.skyTint, t),
                cloudTint = Color.Lerp(a.cloudTint, b.cloudTint, t),
                fogDensity = Mathf.Lerp(a.fogDensity, b.fogDensity, t),
                fogTint = Color.Lerp(a.fogTint, b.fogTint, t),
                exposure = Mathf.Lerp(a.exposure, b.exposure, t),
                saturation = Mathf.Lerp(a.saturation, b.saturation, t),
                contrast = Mathf.Lerp(a.contrast, b.contrast, t),
                temperature = Mathf.Lerp(a.temperature, b.temperature, t),
                colorFilter = Color.Lerp(a.colorFilter, b.colorFilter, t),
                vignette = Mathf.Lerp(a.vignette, b.vignette, t),
                bloom = Mathf.Lerp(a.bloom, b.bloom, t),
            };
        }

        public bool Approximately(in LookValues o, float eps = 0.002f) =>
            Mathf.Abs(sunIntensity - o.sunIntensity) < eps && Close(sunTint, o.sunTint, eps) && overrideSunAngle == o.overrideSunAngle
            && Mathf.Abs(sunElevationDeg - o.sunElevationDeg) < 0.02f && Mathf.Abs(sunAzimuthDeg - o.sunAzimuthDeg) < 0.02f
            && Close(skyTint, o.skyTint, eps) && Close(cloudTint, o.cloudTint, eps) && Mathf.Abs(fogDensity - o.fogDensity) < eps * 4f
            && Close(fogTint, o.fogTint, eps) && Mathf.Abs(exposure - o.exposure) < eps && Mathf.Abs(saturation - o.saturation) < 0.02f
            && Mathf.Abs(contrast - o.contrast) < 0.02f && Mathf.Abs(temperature - o.temperature) < 0.02f && Close(colorFilter, o.colorFilter, eps)
            && Mathf.Abs(vignette - o.vignette) < eps && Mathf.Abs(bloom - o.bloom) < eps;

        static bool Close(Color a, Color b, float eps) =>
            Mathf.Abs(a.r - b.r) < eps && Mathf.Abs(a.g - b.g) < eps && Mathf.Abs(a.b - b.b) < eps;
    }
}
