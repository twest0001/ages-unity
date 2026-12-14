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
        /// <summary>Density of a new height fog, per metre: about 1% fog at 40 m, 20% at 1 km on a level ray.</summary>
        public const float HumanScaleDensityPerM = 0.0005f;
        /// <summary>The library's own default density, kept for presets that want a visible haze.</summary>
        public const float LandscapeDensityPerM = 0.002f;
        /// <summary>Fog opacity at the reference distance above which a human-scale scene looks milky.</summary>
        public const float MilkyOpacity = 0.25f;
        /// <summary>Scenes up to this size (metres across, ground planes ignored) count as human scale.</summary>
        public const float HumanScaleExtentM = 300f;

        /// <summary>
        /// Fog opacity (0..1) of a horizontal ray <paramref name="distanceM"/> long, for a viewer
        /// <paramref name="heightAboveFogM"/> above the fog's height: <see cref="Opacity"/> without the boundary fog.
        /// </summary>
        public static float OpacityAt(SkyHeightFogSettings s, float distanceM, float heightAboveFogM = 0f)
        {
            float h = Mathf.Max(0f, heightAboveFogM);
            return 1f - HeightFogTransmittance(s, 0f, new Vector3(0f, h, 0f), new Vector3(Mathf.Max(0f, distanceM), h, 0f));
        }

        /// <summary>
        /// Opacity (0..1) the sky shaders give the height fog, plus the world boundary fog when it is on, between a
        /// camera at <paramref name="from"/> and a surface at <paramref name="to"/> (world space, Y up), for a fog whose
        /// base height is <paramref name="fogBaseY"/> (the height fog transform's Y). It follows the shader's line
        /// integral for any slanted ray, with the start, end and cutoff distances, the maximum opacity and the
        /// observer height limit. Volumetric (froxel) fog near the camera, local fog volumes and aerial perspective
        /// are not included. Use it to fade transparents, place cameras, or test that nothing below the horizon is void.
        /// </summary>
        public static float Opacity(SkyHeightFogSettings s, float fogBaseY, Vector3 from, Vector3 to)
        {
            float t = HeightFogTransmittance(s, fogBaseY, from, to);
            if (s != null) t *= SkyFogBoundary.Transmittance(s.boundary, fogBaseY, from, to);
            return 1f - t;
        }

        // UE's observer height range above the fog's height (65536 cm), as in the native library.
        const float MaxObserverAboveFogM = 655.36f;
        const float Ln2 = 0.69314718f;

        /// <summary>Transmittance of the exponential height fog alone, step for step as AgesSkyExponentialHeightFog.</summary>
        public static float HeightFogTransmittance(SkyHeightFogSettings s, float fogBaseY, Vector3 from, Vector3 to)
        {
            if (s == null) return 1f;
            float density0 = s.densityPerM, density1 = s.secondDensityPerM;
            float falloff0 = s.heightFalloffPerM, falloff1 = s.secondHeightFalloffPerM;
            float height0 = fogBaseY, height1 = fogBaseY + s.secondHeightOffsetM;

            float maxObserver = float.MaxValue;
            if (density0 > 0f) maxObserver = Mathf.Min(maxObserver, height0 + MaxObserverAboveFogM);
            if (density1 > 0f) maxObserver = Mathf.Min(maxObserver, height1 + MaxObserverAboveFogM);
            float cameraHeight = from.y;
            float observer = Mathf.Min(cameraHeight, maxObserver);
            float collapsed0 = density0 * Exp2(Mathf.Clamp(-falloff0 * (observer - height0), -125f, 126f));
            float collapsed1 = density1 * Exp2(Mathf.Clamp(-falloff1 * (observer - height1), -125f, 126f));

            Vector3 toReceiver = to - from;
            float end = s.endDistanceM;
            float horizontalSqr = toReceiver.x * toReceiver.x + toReceiver.z * toReceiver.z;
            if (end > 0f && horizontalSqr > end * end)
                toReceiver *= end / Mathf.Sqrt(Mathf.Max(1f, horizontalSqr));
            toReceiver.y += cameraHeight - observer;

            float lengthSqr = toReceiver.sqrMagnitude;
            float lengthInv = 1f / Mathf.Sqrt(Mathf.Max(lengthSqr, 1e-8f));
            float length = lengthSqr * lengthInv;

            float originTerms = collapsed0, originTermsSecond = collapsed1;
            float rayLength = length;
            float rayUp = toReceiver.y;
            float exclude = s.startDistanceM;
            if (exclude > 0f)
            {
                float excludeTime = exclude * lengthInv;
                float toExclusionUp = excludeTime * rayUp;
                float exclusionHeight = observer + toExclusionUp;
                rayLength = (1f - excludeTime) * length;
                rayUp -= toExclusionUp;
                originTerms = density0 * Exp2(-Mathf.Max(-127f, falloff0 * (exclusionHeight - height0)));
                originTermsSecond = density1 * Exp2(-Mathf.Max(-127f, falloff1 * (exclusionHeight - height1)));
            }

            float shared = LineIntegral(falloff0, rayUp, originTerms) + LineIntegral(falloff1, rayUp, originTermsSecond);
            float fogFactor = Mathf.Max(Mathf.Clamp01(Exp2(-shared * rayLength)), 1f - s.maxOpacity);
            if (s.cutoffDistanceM > 0f && length > s.cutoffDistanceM) fogFactor = 1f;
            return fogFactor;
        }

        static float LineIntegral(float falloff, float rayUp, float originTerms)
        {
            float x = Mathf.Max(-127f, falloff * rayUp);
            float integral = Mathf.Abs(x) > 0.01f ? (1f - Exp2(-x)) / x : Ln2 - 0.5f * Ln2 * Ln2 * x;
            return originTerms * integral;
        }

        static float Exp2(float x) => Mathf.Pow(2f, x);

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
