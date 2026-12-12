// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Post
{
    /// <summary>Blended Volume values to the library's settings block.</summary>
    internal static unsafe class PostSettingsBuilder
    {
        /// <summary>The bloom kernel image and dirt mask of the last Build; null when none is set.</summary>
        public static Texture KernelTexture, DirtTexture;

        /// <summary>The kernel image used when a convolution bloom has no kernel asset; set by the renderer feature.</summary>
        public static Texture2D DefaultKernel;

        /// <summary>Starts from the library's defaults; values without a component field keep them.</summary>
        public static AgesPostSettings Build(VolumeStack stack, in AgesPostSettings defaults)
        {
            var s = defaults;
            s.features = 0u;
            KernelTexture = DirtTexture = null;

            var exposure = stack.GetComponent<AgesAutoExposure>();
            if (exposure != null && exposure.IsActive())
            {
                s.features |= AgesPostH.AGES_POST_FEATURE_EXPOSURE;
                s.exposure.method = (int)exposure.method.value;
                s.exposure.bias_ev = exposure.compensation.value;
                s.exposure.low_percent = exposure.lowPercent.value;
                s.exposure.high_percent = exposure.highPercent.value;
                s.exposure.min_ev100 = exposure.minEv100.value;
                s.exposure.max_ev100 = exposure.maxEv100.value;
                s.exposure.speed_up = exposure.speedUp.value;
                s.exposure.speed_down = exposure.speedDown.value;
                s.exposure.apply_physical_camera = exposure.usePhysicalCamera.value ? 1u : 0u;
                s.exposure.shutter_speed = exposure.shutterSpeed.value;
                s.exposure.iso = exposure.iso.value;
            }

            var local = stack.GetComponent<AgesLocalExposure>();
            if (local != null && local.IsActive())
            {
                s.features |= AgesPostH.AGES_POST_FEATURE_LOCAL_EXPOSURE;
                s.local_exposure.highlight_contrast = local.highlightContrast.value;
                s.local_exposure.shadow_contrast = local.shadowContrast.value;
                s.local_exposure.highlight_threshold = local.highlightThreshold.value;
                s.local_exposure.shadow_threshold = local.shadowThreshold.value;
                s.local_exposure.detail_strength = local.detailStrength.value;
                s.local_exposure.middle_grey_bias_ev = local.middleGreyBias.value;
            }

            var dof = stack.GetComponent<AgesDepthOfField>();
            if (dof != null)
            {
                // The aperture also drives a physical camera's exposure.
                if (dof.enable.value) s.depth_of_field.fstop = dof.aperture.value;
                if (dof.IsActive())
                {
                    s.features |= AgesPostH.AGES_POST_FEATURE_DEPTH_OF_FIELD;
                    s.depth_of_field.focal_distance_m = dof.focalDistance.value;
                    s.depth_of_field.blade_count = dof.bladeCount.value;
                    s.depth_of_field.min_fstop = dof.minAperture.value;
                    s.depth_of_field.sensor_width_mm = dof.sensorWidth.value;
                    s.depth_of_field.squeeze_factor = dof.squeeze.value;
                    s.depth_of_field.petzval_bokeh = dof.swirl.value;
                    s.depth_of_field.barrel_radius = dof.barrelRadius.value;
                    s.depth_of_field.barrel_length = dof.barrelLength.value;
                }
            }

            var bloom = stack.GetComponent<AgesConvolutionBloom>();
            if (bloom != null && bloom.IsActive())
            {
                s.features |= AgesPostH.AGES_POST_FEATURE_CONVOLUTION_BLOOM;
                s.bloom.intensity = bloom.intensity.value;
                s.bloom.size = bloom.size.value;
                s.bloom.scatter_dispersion = bloom.scatterDispersion.value;
                s.bloom.dirt_intensity = bloom.dirtMask.value != null ? bloom.dirtIntensity.value : 0f;
                DirtTexture = s.bloom.dirt_intensity > 0f ? bloom.dirtMask.value : null;
                var kernel = bloom.kernel.value;
                Texture2D texture = kernel != null ? kernel.texture : null;
                Vector2 center = kernel != null ? kernel.center : new Vector2(0.5f, 0.5f);
                if (texture == null)
                {
                    texture = DefaultKernel;
                    center = new Vector2(0.5f, 0.5f);
                }
                if (texture != null)
                {
                    KernelTexture = texture;
                    s.bloom.kernel_id = unchecked((uint)RuntimeHelpers.GetHashCode(texture) + texture.updateCount * 397u);
                    s.bloom.kernel_width = (uint)texture.width;
                    s.bloom.kernel_height = (uint)texture.height;
                    s.bloom.center_u = center.x;
                    s.bloom.center_v = center.y;
                }
            }

            var flares = stack.GetComponent<AgesLensFlares>();
            if (flares != null && flares.IsActive())
            {
                s.features |= AgesPostH.AGES_POST_FEATURE_LENS_FLARES;
                s.flares.intensity = flares.intensity.value;
                var tint = flares.tint.value.linear;
                s.flares.tint[0] = tint.r;
                s.flares.tint[1] = tint.g;
                s.flares.tint[2] = tint.b;
                s.flares.threshold = flares.threshold.value;
                s.flares.bokeh_size_percent = flares.bokehSize.value;
                for (int i = 0; i < 8; i++)
                {
                    if (i >= flares.ghostCount.value)
                    {
                        s.flares.ghost_tints[4 * i] = s.flares.ghost_tints[4 * i + 1] = s.flares.ghost_tints[4 * i + 2] = 0f;
                        continue;
                    }
                    // The ghost's size and offset follow its fourth value about one half.
                    s.flares.ghost_tints[4 * i + 3] = 0.5f + flares.ghostScale.value * (s.flares.ghost_tints[4 * i + 3] - 0.5f);
                }
            }
            return s;
        }
    }
}
