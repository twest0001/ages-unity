// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Sky
{
    /// <summary>
    /// How hazy the height fog looks at a human-sized distance. A new height fog starts
    /// gentle so a room, a courtyard or a street at 20 to 50 m stays crisp; the library's
    /// own default (0.002 per metre, tuned for a landscape seen over kilometres) lifts the
    /// shadows and washes colour out of a scene that small.
    /// </summary>
    public static class SkyHaze
    {
        /// <summary>Density of a new height fog, per metre: about 2% fog at 40 m, 40% at 1 km.</summary>
        public const float HumanScaleDensityPerM = 0.0005f;
        /// <summary>The library's own default density, kept for presets that want a visible haze.</summary>
        public const float LandscapeDensityPerM = 0.002f;
        /// <summary>Fog opacity at the reference distance above which a human-scale scene looks milky.</summary>
        public const float MilkyOpacity = 0.25f;
        /// <summary>Scenes up to this size (metres across, ground planes ignored) count as human scale.</summary>
        public const float HumanScaleExtentM = 300f;

        /// <summary>Fog opacity (0..1) over <paramref name="distanceM"/> for a viewer <paramref name="heightAboveFogM"/> above the fog's height.</summary>
        public static float OpacityAt(SkyHeightFogSettings s, float distanceM, float heightAboveFogM = 0f)
        {
            float d = Mathf.Max(0f, distanceM - s.startDistanceM);
            float h = Mathf.Max(0f, heightAboveFogM);
            float first = s.densityPerM * Mathf.Pow(2f, -Mathf.Min(s.heightFalloffPerM * h, 120f));
            float offset = Mathf.Max(0f, h - s.secondHeightOffsetM);
            float second = s.secondDensityPerM * Mathf.Pow(2f, -Mathf.Min(s.secondHeightFalloffPerM * offset, 120f));
            return Mathf.Min(1f - Mathf.Exp(-(first + second) * d), s.maxOpacity);
        }

        /// <summary>Distance at which to judge a scene that is <paramref name="extentM"/> across: half of it, between 20 and 50 m.</summary>
        public static float ReferenceDistanceM(float extentM) => Mathf.Clamp(extentM * 0.5f, 20f, 50f);

        /// <summary>True when the fog would make a scene of this size look milky.</summary>
        public static bool TooDenseForScene(SkyHeightFogSettings s, float extentM, float heightAboveFogM = 0f)
        {
            if (extentM <= 0f || extentM > HumanScaleExtentM) return false;
            return OpacityAt(s, ReferenceDistanceM(extentM), heightAboveFogM) > MilkyOpacity;
        }
    }
}
