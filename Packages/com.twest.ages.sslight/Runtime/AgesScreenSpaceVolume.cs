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
    [UnityEngine.Icon("Packages/com.twest.ages.sslight/Editor/Icons/AgesSslightAsset.png")]
    public sealed class AgesScreenSpaceVolume : VolumeComponent
    {
        [UnityEngine.Tooltip("Quality preset for the screen-space effects; higher looks better and costs more.")]
        public AgesScreenSpaceQualityParameter quality = new AgesScreenSpaceQualityParameter(AgesScreenSpaceQuality.High);

        [UnityEngine.Tooltip("Turn on screen-space ambient occlusion.")]
        public BoolParameter ambientOcclusion = new BoolParameter(false);
        [UnityEngine.Tooltip("Strength of the ambient occlusion, from 0 (none) to 1 (full).")]
        public ClampedFloatParameter aoIntensity = new ClampedFloatParameter(0.5f, 0f, 1f);
        [UnityEngine.Tooltip("Contrast curve of the occlusion; higher makes dark areas darker.")]
        public ClampedFloatParameter aoPower = new ClampedFloatParameter(2f, 0.1f, 8f);
        [UnityEngine.Tooltip("Radius in meters around each pixel that is searched for occluders.")]
        public ClampedFloatParameter aoRadius = new ClampedFloatParameter(2f, 0.01f, 100f);
        [UnityEngine.Tooltip("How much occluders are treated as thick, from 0 to 1.")]
        public ClampedFloatParameter aoThicknessBlend = new ClampedFloatParameter(0.5f, 0f, 1f);
        [UnityEngine.Tooltip("Distance in meters from the camera where the occlusion starts to fade out.")]
        public ClampedFloatParameter aoFadeDistance = new ClampedFloatParameter(80f, 0f, 200f);
        [UnityEngine.Tooltip("Length in meters over which the occlusion fades out.")]
        public ClampedFloatParameter aoFadeRadius = new ClampedFloatParameter(50f, 0.01f, 200f);
        [UnityEngine.Tooltip("Weight of the previous frame in the temporal blend; lower is smoother but may ghost.")]
        public ClampedFloatParameter aoTemporalWeight = new ClampedFloatParameter(0.1f, 0.01f, 1f);

        [UnityEngine.Tooltip("Turn on screen-space contact shadows.")]
        public BoolParameter contactShadows = new BoolParameter(false);
        [UnityEngine.Tooltip("Length of the contact shadows; in meters when the option below is on, otherwise a share of the screen.")]
        public ClampedFloatParameter shadowLength = new ClampedFloatParameter(0.05f, 0f, 100f);
        [UnityEngine.Tooltip("Measure the shadow length in meters instead of a share of the screen.")]
        public BoolParameter shadowLengthInWorld = new BoolParameter(false);
        [UnityEngine.Tooltip("Strength of the contact shadows, from 0 (none) to 1 (full).")]
        public ClampedFloatParameter shadowCastingIntensity = new ClampedFloatParameter(1f, 0f, 1f);
        [UnityEngine.Tooltip("Assumed thickness of surfaces for the shadow trace, in meters; higher misses fewer thin casters.")]
        public ClampedFloatParameter shadowSurfaceThickness = new ClampedFloatParameter(0.005f, 0.0001f, 1f);
        [UnityEngine.Tooltip("Contrast of the shadow edge; higher gives harder edges.")]
        public ClampedFloatParameter shadowContrast = new ClampedFloatParameter(4f, 1f, 64f);

        [UnityEngine.Tooltip("Turn on screen-space reflections.")]
        public BoolParameter reflections = new BoolParameter(false);
        [UnityEngine.Tooltip("Strength of the reflections, from 0 (none) to 1 (full).")]
        public ClampedFloatParameter reflectionIntensity = new ClampedFloatParameter(1f, 0f, 1f);
        [UnityEngine.Tooltip("Roughest surface that still gets reflections, from 0 (mirror) to 1; higher reflects on more surfaces.")]
        public ClampedFloatParameter reflectionMaxRoughness = new ClampedFloatParameter(0.6f, 0.01f, 1f);

        [UnityEngine.Tooltip("Turn on screen-space subsurface scattering.")]
        public BoolParameter subsurface = new BoolParameter(false);
        [UnityEngine.Tooltip("Scale of the subsurface scattering effect; higher spreads light farther.")]
        public ClampedFloatParameter subsurfaceScale = new ClampedFloatParameter(1f, 0f, 100f);
    }
}
