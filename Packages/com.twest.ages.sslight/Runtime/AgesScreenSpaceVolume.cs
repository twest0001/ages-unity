// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.ScreenSpace
{
    public enum AgesScreenSpaceQuality { Low = 0, Medium = 1, High = 2, Ultra = 3 }

    [Serializable]
    public sealed class AgesScreenSpaceQualityParameter : VolumeParameter<AgesScreenSpaceQuality>
    {
        public AgesScreenSpaceQualityParameter(AgesScreenSpaceQuality value, bool overrideState = false)
            : base(value, overrideState) { }
    }

    /// <summary>
    /// Per-camera settings of the screen-space effects. Distances are metres.
    /// Defaults match ages_sslight's High preset.
    /// Read by AgesScreenSpaceRendererFeature.
    /// </summary>
    [Serializable, VolumeComponentMenu("AGES/Screen Space Lighting")]
    [SupportedOnRenderPipeline(typeof(UniversalRenderPipelineAsset))]
    public sealed class AgesScreenSpaceVolume : VolumeComponent
    {
        public AgesScreenSpaceQualityParameter quality = new AgesScreenSpaceQualityParameter(AgesScreenSpaceQuality.High);

        public BoolParameter ambientOcclusion = new BoolParameter(false);
        public ClampedFloatParameter aoIntensity = new ClampedFloatParameter(0.5f, 0f, 1f);
        public ClampedFloatParameter aoPower = new ClampedFloatParameter(2f, 0.1f, 8f);
        public ClampedFloatParameter aoRadius = new ClampedFloatParameter(2f, 0.01f, 100f);
        public ClampedFloatParameter aoThicknessBlend = new ClampedFloatParameter(0.5f, 0f, 1f);
        public ClampedFloatParameter aoFadeDistance = new ClampedFloatParameter(80f, 0f, 200f);
        public ClampedFloatParameter aoFadeRadius = new ClampedFloatParameter(50f, 0.01f, 200f);
        public ClampedFloatParameter aoTemporalWeight = new ClampedFloatParameter(0.1f, 0.01f, 1f);

        public BoolParameter contactShadows = new BoolParameter(false);
        public ClampedFloatParameter shadowLength = new ClampedFloatParameter(0.05f, 0f, 100f);
        public BoolParameter shadowLengthInWorld = new BoolParameter(false);
        public ClampedFloatParameter shadowCastingIntensity = new ClampedFloatParameter(1f, 0f, 1f);
        public ClampedFloatParameter shadowSurfaceThickness = new ClampedFloatParameter(0.005f, 0.0001f, 1f);
        public ClampedFloatParameter shadowContrast = new ClampedFloatParameter(4f, 1f, 64f);

        public BoolParameter reflections = new BoolParameter(false);
        public ClampedFloatParameter reflectionIntensity = new ClampedFloatParameter(1f, 0f, 1f);
        public ClampedFloatParameter reflectionMaxRoughness = new ClampedFloatParameter(0.6f, 0.01f, 1f);

        public BoolParameter subsurface = new BoolParameter(false);
        public ClampedFloatParameter subsurfaceScale = new ClampedFloatParameter(1f, 0f, 100f);
    }
}
