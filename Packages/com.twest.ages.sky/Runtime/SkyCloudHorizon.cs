// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Sky
{
    /// <summary>
    /// Clouds near the horizon, as the shaders do it. The far end of the layer
    /// (AgesSkyCloudFarFade in AgesSkyCloudTracing.hlsl): a view ray that enters the layer past
    /// tracingStartMaxDistance traces no cloud, so the clouds fade out over the last half of that
    /// range instead of ending in a hard line of grazing-angle specks. The fog over them
    /// (AgesSkyCloudFogOver in ages_sky_fog_boundary.hlsl): near the horizon the part of a cloud the
    /// fog hides fades into the sky behind it rather than taking the fog colour.
    /// </summary>
    public static class SkyCloudHorizon
    {
        /// <summary>Fraction of tracingStartMaxDistance where the fade begins.</summary>
        public const float FarFadeStart = 0.5f;

        /// <summary>1 for clouds entered near the camera, 0 from the start limit on.</summary>
        public static float FarFade(float entryDistance, float startMaxDistance)
        {
            if (startMaxDistance <= 0f) return 1f;
            float a = startMaxDistance * FarFadeStart;
            float x = Mathf.Clamp01((entryDistance - a) / (startMaxDistance - a));
            return 1f - x * x * (3f - 2f * x);
        }

        /// <summary>A traced cloud pixel (light, mean transmittance) faded: light and opacity scale together.</summary>
        public static Vector4 Apply(Vector3 luminance, float transmittance, float fade) =>
            new Vector4(luminance.x * fade, luminance.y * fade, luminance.z * fade, 1f - fade * (1f - transmittance));

        /// <summary>Fog over a cloud. cloud and fog: rgb light, a transmittance; horizon: 0 above the cloud horizon fade, 1 at the horizon.</summary>
        public static Vector4 FogOver(Vector4 cloud, Vector4 fog, float horizon)
        {
            float coverage = Mathf.Clamp01(1f - cloud.w);
            var painted = new Vector3(cloud.x * fog.w + coverage * fog.x, cloud.y * fog.w + coverage * fog.y, cloud.z * fog.w + coverage * fog.z);
            var faded = new Vector3(cloud.x * fog.w, cloud.y * fog.w, cloud.z * fog.w);
            float keep = 1f - horizon * (1f - fog.w);
            var rgb = Vector3.Lerp(painted, faded, horizon);
            return new Vector4(rgb.x, rgb.y, rgb.z, 1f - coverage * keep);
        }
    }
}
