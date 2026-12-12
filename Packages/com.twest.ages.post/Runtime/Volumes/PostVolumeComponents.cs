// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Volume components. URP's Volume framework blends them; PostSettingsBuilder
// turns the blended values into the library's settings. The initial values here
// are this package's own choices for URP scenes.
using System;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Post
{
    public enum PostExposureMethod
    {
        Histogram = AgesPostH.AGES_POST_EXPOSURE_HISTOGRAM,
        Manual = AgesPostH.AGES_POST_EXPOSURE_MANUAL,
    }

    [Serializable]
    public sealed class PostExposureMethodParameter : VolumeParameter<PostExposureMethod>
    {
        public PostExposureMethodParameter(PostExposureMethod value, bool overrideState = false) : base(value, overrideState) { }
    }

    [Serializable]
    public sealed class AgesBloomKernelParameter : VolumeParameter<AgesBloomKernel>
    {
        public AgesBloomKernelParameter(AgesBloomKernel value, bool overrideState = false) : base(value, overrideState) { }
    }

    [Serializable, VolumeComponentMenu("AGES/Depth Of Field"), SupportedOnRenderPipeline(typeof(UniversalRenderPipelineAsset))]
    public sealed class AgesDepthOfField : VolumeComponent
    {
        public BoolParameter enable = new BoolParameter(false);
        [Tooltip("Distance in metres that is in focus. 0 turns depth of field off.")]
        public MinFloatParameter focalDistance = new MinFloatParameter(5f, 0f);
        [Tooltip("f-stop. Smaller numbers blur more.")]
        public ClampedFloatParameter aperture = new ClampedFloatParameter(2.8f, 1f, 32f);
        public ClampedIntParameter bladeCount = new ClampedIntParameter(7, 4, 16);
        [Tooltip("Widest f-stop of the lens; shapes the blade curvature. 0 = straight blades.")]
        public ClampedFloatParameter minAperture = new ClampedFloatParameter(1.4f, 0f, 32f);
        [Tooltip("Sensor width in mm.")]
        public MinFloatParameter sensorWidth = new MinFloatParameter(36f, 0.1f);
        public ClampedFloatParameter squeeze = new ClampedFloatParameter(1f, 1f, 2f);
        public ClampedFloatParameter swirl = new ClampedFloatParameter(0f, -10f, 10f);
        public MinFloatParameter barrelRadius = new MinFloatParameter(5f, 0f);
        public MinFloatParameter barrelLength = new MinFloatParameter(0f, 0f);

        public bool IsActive() => enable.value && focalDistance.value > 0f;
    }

    [Serializable, VolumeComponentMenu("AGES/Auto Exposure"), SupportedOnRenderPipeline(typeof(UniversalRenderPipelineAsset))]
    public sealed class AgesAutoExposure : VolumeComponent
    {
        public BoolParameter enable = new BoolParameter(false);
        public PostExposureMethodParameter method = new PostExposureMethodParameter(PostExposureMethod.Histogram);
        [Tooltip("Exposure compensation in stops. +1 is twice as bright.")]
        public FloatParameter compensation = new FloatParameter(0f);
        public ClampedFloatParameter lowPercent = new ClampedFloatParameter(10f, 0f, 100f);
        public ClampedFloatParameter highPercent = new ClampedFloatParameter(90f, 0f, 100f);
        [Tooltip("Lowest scene brightness (EV100) the exposure adapts to.")]
        public FloatParameter minEv100 = new FloatParameter(-4f);
        public FloatParameter maxEv100 = new FloatParameter(16f);
        [Tooltip("Stops per second toward a brighter scene.")]
        public MinFloatParameter speedUp = new MinFloatParameter(3f, 0.02f);
        public MinFloatParameter speedDown = new MinFloatParameter(1f, 0.02f);
        [Tooltip("Manual only. On: aperture, shutter and ISO set the exposure, which needs physical light values; a default URP scene turns almost black. Off: exposure is 2^compensation.")]
        public BoolParameter usePhysicalCamera = new BoolParameter(false);
        [Tooltip("1/s.")]
        public MinFloatParameter shutterSpeed = new MinFloatParameter(60f, 0.01f);
        public MinFloatParameter iso = new MinFloatParameter(100f, 1f);

        public bool IsActive() => enable.value;
    }

    [Serializable, VolumeComponentMenu("AGES/Local Exposure"), SupportedOnRenderPipeline(typeof(UniversalRenderPipelineAsset))]
    public sealed class AgesLocalExposure : VolumeComponent
    {
        public BoolParameter enable = new BoolParameter(false);
        [Tooltip("1 = unchanged. Lower values compress bright areas.")]
        public ClampedFloatParameter highlightContrast = new ClampedFloatParameter(0.8f, 0f, 1f);
        public ClampedFloatParameter shadowContrast = new ClampedFloatParameter(0.8f, 0f, 1f);
        [Tooltip("Stops above middle grey left untouched.")]
        public ClampedFloatParameter highlightThreshold = new ClampedFloatParameter(0f, 0f, 4f);
        public ClampedFloatParameter shadowThreshold = new ClampedFloatParameter(0f, 0f, 4f);
        public ClampedFloatParameter detailStrength = new ClampedFloatParameter(1f, 0f, 4f);
        public ClampedFloatParameter middleGreyBias = new ClampedFloatParameter(0f, -15f, 15f);

        public bool IsActive() => enable.value &&
            (highlightContrast.value != 1f || shadowContrast.value != 1f || detailStrength.value != 1f);
    }

    [Serializable, VolumeComponentMenu("AGES/Convolution Bloom"), SupportedOnRenderPipeline(typeof(UniversalRenderPipelineAsset))]
    public sealed class AgesConvolutionBloom : VolumeComponent
    {
        public BoolParameter enable = new BoolParameter(false);
        public MinFloatParameter intensity = new MinFloatParameter(1f, 0f);
        [Tooltip("Kernel size relative to the shorter side of the view.")]
        public ClampedFloatParameter size = new ClampedFloatParameter(1f, 0f, 1f);
        public MinFloatParameter scatterDispersion = new MinFloatParameter(1f, 0f);
        public AgesBloomKernelParameter kernel = new AgesBloomKernelParameter(null);
        public Texture2DParameter dirtMask = new Texture2DParameter(null);
        public MinFloatParameter dirtIntensity = new MinFloatParameter(0f, 0f);

        public bool IsActive() => enable.value && intensity.value > 0f;
    }

    [Serializable, VolumeComponentMenu("AGES/Lens Flares"), SupportedOnRenderPipeline(typeof(UniversalRenderPipelineAsset))]
    public sealed class AgesLensFlares : VolumeComponent
    {
        public BoolParameter enable = new BoolParameter(false);
        public MinFloatParameter intensity = new MinFloatParameter(0.25f, 0f);
        public ColorParameter tint = new ColorParameter(Color.white, false, false, true);
        [Tooltip("Only pixels brighter than this make flares. Measured on the exposed scene colour, the sum of its three channels: 8 is a very bright light or sun glint in an auto-exposed scene.")]
        public MinFloatParameter threshold = new MinFloatParameter(8f, 0f);
        [Tooltip("Percent of the view width. This is the soft halo around each bright pixel.")]
        public ClampedFloatParameter bokehSize = new ClampedFloatParameter(1.5f, 0f, 32f);
        [Tooltip("How many of the eight ghosts are drawn, starting from the one nearest the light.")]
        public ClampedIntParameter ghostCount = new ClampedIntParameter(4, 0, 8);
        [Tooltip("Size and spread of the ghosts, 1 is the full table.")]
        public ClampedFloatParameter ghostScale = new ClampedFloatParameter(0.6f, 0.1f, 1f);

        public bool IsActive() => enable.value && intensity.value > 0f;
    }
}
