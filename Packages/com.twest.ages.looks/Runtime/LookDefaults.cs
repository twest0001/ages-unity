// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Storm;
using UnityEngine;

namespace Ages.Looks
{
    /// <summary>The looks that come with the package: a calm afternoon, a dark peak, a blue eye and a dusk aftermath.</summary>
    public static class LookDefaults
    {
        public const string CalmAfternoon = "Calm afternoon";
        public const string BuildUp = "Heavy build-up";
        public const string DarkPeak = "Dark peak storm";
        public const string HurricaneEye = "Hurricane eye, blue sky";
        public const string BackWall = "Back wall";
        public const string DuskAftermath = "Dusk aftermath";

        public static string NameFor(StormPhaseKind kind)
        {
            switch (kind)
            {
                case StormPhaseKind.Calm: return CalmAfternoon;
                case StormPhaseKind.BuildUp: return BuildUp;
                case StormPhaseKind.Peak: return DarkPeak;
                case StormPhaseKind.Eye: return HurricaneEye;
                case StormPhaseKind.BackWall: return BackWall;
                default: return DuskAftermath;
            }
        }

        static Color C(float r, float g, float b) => new Color(r, g, b, 1f);

        public static LookValues For(StormPhaseKind kind)
        {
            var v = LookValues.Neutral;
            switch (kind)
            {
                case StormPhaseKind.Calm: // warm, bright, a little punch
                    v.sunIntensity = 1f; v.sunTint = C(1f, 0.97f, 0.9f);
                    v.fogDensity = 1f; v.saturation = 8f; v.contrast = 4f; v.temperature = 8f; v.vignette = 0.12f; v.bloom = 0.15f;
                    break;
                case StormPhaseKind.BuildUp: // sun fades behind a grey-green sky
                    v.sunIntensity = 0.6f; v.sunTint = C(0.92f, 0.94f, 1f);
                    v.skyTint = C(0.82f, 0.88f, 0.95f); v.cloudTint = C(0.78f, 0.82f, 0.88f);
                    v.fogDensity = 1.25f; v.fogTint = C(0.88f, 0.93f, 0.93f);
                    v.exposure = -0.3f; v.saturation = -10f; v.contrast = 8f; v.temperature = -5f; v.vignette = 0.22f; v.bloom = 0.25f;
                    break;
                case StormPhaseKind.Peak: // dark, cold, thick with spray (fog up to 1.5x: more flattens a street into grey)
                    v.sunIntensity = 0.38f; v.sunTint = C(0.74f, 0.82f, 1f);
                    v.skyTint = C(0.62f, 0.68f, 0.8f); v.cloudTint = C(0.58f, 0.62f, 0.7f);
                    v.fogDensity = 1.5f; v.fogTint = C(0.72f, 0.78f, 0.85f);
                    v.exposure = -0.2f; v.saturation = -28f; v.contrast = 16f; v.temperature = -16f; v.vignette = 0.38f; v.bloom = 0.35f;
                    break;
                case StormPhaseKind.Eye: // calm blue hole in the cloud wall
                    v.sunIntensity = 1.15f; v.sunTint = C(1f, 0.98f, 0.94f);
                    v.overrideSunAngle = true; v.sunElevationDeg = 62f; v.sunAzimuthDeg = 160f;
                    v.skyTint = C(0.85f, 1f, 1.35f); v.cloudTint = C(1f, 1f, 1f);
                    v.fogDensity = 0.35f; v.fogTint = C(0.9f, 0.95f, 1f);
                    v.exposure = 0.15f; v.saturation = 14f; v.contrast = 6f; v.temperature = -4f; v.vignette = 0.28f; v.bloom = 0.2f;
                    break;
                case StormPhaseKind.BackWall: // darker again, greener
                    v.sunIntensity = 0.4f; v.sunTint = C(0.78f, 0.86f, 0.97f);
                    v.skyTint = C(0.52f, 0.6f, 0.62f); v.cloudTint = C(0.48f, 0.52f, 0.54f);
                    v.fogDensity = 1.6f; v.fogTint = C(0.74f, 0.82f, 0.82f);
                    v.exposure = -0.2f; v.saturation = -22f; v.contrast = 14f; v.temperature = -10f; v.vignette = 0.34f; v.bloom = 0.3f;
                    break;
                default: // clearing storm at dusk: low warm sun, thin broken clouds, deep blue overhead, windows glowing
                    v.sunIntensity = 1f; v.sunTint = C(1f, 0.8f, 0.58f);
                    v.overrideSunAngle = true; v.sunElevationDeg = 9f; v.sunAzimuthDeg = 250f;
                    v.skyTint = C(1f, 1f, 1.08f); v.cloudTint = C(1f, 0.9f, 0.84f);
                    v.fogDensity = 1f; v.fogTint = C(1f, 0.84f, 0.72f);
                    v.exposure = 0.7f; v.saturation = 6f; v.contrast = 6f; v.temperature = 8f; v.vignette = 0.2f; v.bloom = 0.45f;
                    break;
            }
            return v;
        }

        /// <summary>A look set with one default look for each phase kind (in memory; the editor saves them as assets).</summary>
        public static LookSet CreateSet()
        {
            var set = ScriptableObject.CreateInstance<LookSet>();
            set.name = "Storm looks";
            foreach (StormPhaseKind kind in System.Enum.GetValues(typeof(StormPhaseKind)))
                set.slots.Add(new LookSlot { kind = kind, preset = LookPreset.Create(NameFor(kind), For(kind)) });
            return set;
        }
    }
}
