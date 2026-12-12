// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Sky
{
    /// <summary>
    /// How much the clouds are traced. High is the library's desktop default (the engine's own
    /// defaults for the volumetric render target and cloud sample counts).
    /// </summary>
    public enum SkyCloudQuality
    {
        [InspectorName("Same as quality settings")] FromQualitySettings = 0,
        Low = 1,
        Medium = 2,
        High = 3,
        Cinematic = 4,
    }

    /// <summary>The cloud values each <see cref="SkyCloudQuality"/> sets on the quality block.</summary>
    public static class SkyCloudQualityMap
    {
        /// <summary>Frames a still camera needs for the reconstruction history to settle.</summary>
        public const uint ConvergeFrames = 48;

        public const string NoiseTooltip =
            "Sets how finely the clouds are traced. Noise drops with a higher level, which takes more samples along each ray " +
            "and traces more pixels. In the editor the image also settles over about 48 frames while the camera is still, " +
            "and the views repaint until it has. Cinematic traces every pixel with no history to smooth it, so it is the cleanest and the slowest.";

        /// <summary>Applies the level to the cloud fields of <paramref name="q"/>; the quality settings are kept for FromQualitySettings.</summary>
        public static void Apply(SkyCloudQuality level, ref AgesSkyQuality q)
        {
            switch (level)
            {
                case SkyCloudQuality.Low:
                    q.cloud_rt_mode = AgesSkyH.AGES_SKY_CLOUD_RT_QUARTER_TRACE_HALF_RECONSTRUCT;
                    q.cloud_view_ray_sample_max_count = 256f;
                    q.cloud_reflection_ray_sample_max_count = 32f;
                    q.cloud_shadow_view_ray_sample_max_count = 32f;
                    q.cloud_shadow_reflection_ray_sample_max_count = 12f;
                    q.cloud_shadow_map_max_resolution = 1024;
                    q.cloud_shadow_map_ray_sample_max_count = 64f;
                    q.cloud_sky_ao_trace_sample_count = 6;
                    break;
                case SkyCloudQuality.Medium:
                    q.cloud_rt_mode = AgesSkyH.AGES_SKY_CLOUD_RT_QUARTER_TRACE_HALF_RECONSTRUCT;
                    q.cloud_view_ray_sample_max_count = 512f;
                    q.cloud_reflection_ray_sample_max_count = 48f;
                    q.cloud_shadow_view_ray_sample_max_count = 48f;
                    q.cloud_shadow_reflection_ray_sample_max_count = 16f;
                    q.cloud_shadow_map_max_resolution = 1024;
                    q.cloud_shadow_map_ray_sample_max_count = 96f;
                    q.cloud_sky_ao_trace_sample_count = 8;
                    break;
                case SkyCloudQuality.High: // the library's desktop values
                    q.cloud_rt_mode = AgesSkyH.AGES_SKY_CLOUD_RT_QUARTER_TRACE_HALF_RECONSTRUCT;
                    q.cloud_upsampling_mode = 4;
                    q.cloud_view_ray_sample_max_count = 768f;
                    q.cloud_reflection_ray_sample_max_count = 80f;
                    q.cloud_shadow_view_ray_sample_max_count = 80f;
                    q.cloud_shadow_reflection_ray_sample_max_count = 24f;
                    q.cloud_shadow_map_max_resolution = 2048;
                    q.cloud_shadow_map_ray_sample_max_count = 128f;
                    q.cloud_sky_ao_trace_sample_count = 10;
                    break;
                case SkyCloudQuality.Cinematic:
                    q.cloud_rt_mode = AgesSkyH.AGES_SKY_CLOUD_RT_FULL_TRACE;
                    q.cloud_view_ray_sample_max_count = 1024f;
                    q.cloud_reflection_ray_sample_max_count = 160f;
                    q.cloud_shadow_view_ray_sample_max_count = 160f;
                    q.cloud_shadow_reflection_ray_sample_max_count = 48f;
                    q.cloud_shadow_map_max_resolution = 4096;
                    q.cloud_shadow_map_ray_sample_max_count = 256f;
                    q.cloud_sky_ao_trace_sample_count = 16;
                    break;
            }
        }
    }
}
