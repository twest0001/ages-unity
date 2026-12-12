// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Sky
{
    public enum SkyQualityPreset
    {
        Desktop = AgesSkyH.AGES_SKY_PRESET_DESKTOP,
        [InspectorName("Low-end")] LowEnd = AgesSkyH.AGES_SKY_PRESET_LOW_END,
        [InspectorName("LUT only")] LutOnly = AgesSkyH.AGES_SKY_PRESET_LUT_ONLY,
        Cinematic = AgesSkyH.AGES_SKY_PRESET_CINEMATIC,
    }

    [Flags]
    public enum SkyFeatures
    {
        Atmosphere = (int)AgesSkyH.AGES_SKY_FEATURE_ATMOSPHERE,
        HeightFog = (int)AgesSkyH.AGES_SKY_FEATURE_HEIGHT_FOG,
        VolumetricFog = (int)AgesSkyH.AGES_SKY_FEATURE_VOLUMETRIC_FOG,
        Clouds = (int)AgesSkyH.AGES_SKY_FEATURE_CLOUDS,
        LocalFog = (int)AgesSkyH.AGES_SKY_FEATURE_LOCAL_FOG,
        CloudShadows = (int)AgesSkyH.AGES_SKY_FEATURE_CLOUD_SHADOWS,
        CloudSkyAo = (int)AgesSkyH.AGES_SKY_FEATURE_CLOUD_SKY_AO,
    }

    [Flags]
    public enum AtmosphereQualityFlags
    {
        FastSkyLut = (int)AgesSkyH.AGES_SKY_ATMO_FAST_SKY_LUT,
        FastApOnOpaque = (int)AgesSkyH.AGES_SKY_ATMO_FAST_AP_ON_OPAQUE,
        HighQualityMultiScattering = (int)AgesSkyH.AGES_SKY_ATMO_MS_HIGH_QUALITY,
        Lut32 = (int)AgesSkyH.AGES_SKY_ATMO_LUT32,
        SmallTransmittance = (int)AgesSkyH.AGES_SKY_ATMO_TRANSMITTANCE_SMALL,
        PerPixelNoise = (int)AgesSkyH.AGES_SKY_ATMO_PER_PIXEL_NOISE,
        SampleLightShadow = (int)AgesSkyH.AGES_SKY_ATMO_SAMPLE_LIGHT_SHADOW,
        DistantSkyLight = (int)AgesSkyH.AGES_SKY_ATMO_DISTANT_SKY_LIGHT,
        ApDepthTest = (int)AgesSkyH.AGES_SKY_ATMO_AP_DEPTH_TEST,
    }

    [Flags]
    public enum FogQualityFlags
    {
        TemporalReprojection = (int)AgesSkyH.AGES_SKY_VFOG_TEMPORAL_REPROJECTION,
        Jitter = (int)AgesSkyH.AGES_SKY_VFOG_JITTER,
        Emissive = (int)AgesSkyH.AGES_SKY_VFOG_EMISSIVE,
        ConservativeDepth = (int)AgesSkyH.AGES_SKY_VFOG_CONSERVATIVE_DEPTH,
        LocalLights = (int)AgesSkyH.AGES_SKY_VFOG_LOCAL_LIGHTS,
        LocalLightShadows = (int)AgesSkyH.AGES_SKY_VFOG_LOCAL_LIGHT_SHADOWS,
    }

    [Flags]
    public enum CloudQualityFlags
    {
        AerialPerspective = (int)AgesSkyH.AGES_SKY_CLOUD_AERIAL_PERSPECTIVE,
        DistantSkyLight = (int)AgesSkyH.AGES_SKY_CLOUD_DISTANT_SKY_LIGHT,
        AtmosphericLights = (int)AgesSkyH.AGES_SKY_CLOUD_ATMOSPHERIC_LIGHTS,
        LocalLights = (int)AgesSkyH.AGES_SKY_CLOUD_LOCAL_LIGHTS,
        ApplyFogLate = (int)AgesSkyH.AGES_SKY_CLOUD_APPLY_FOG_LATE,
        ApplyFogAllPixels = (int)AgesSkyH.AGES_SKY_CLOUD_APPLY_FOG_ALL_PIXELS,
        ReprojectionBox = (int)AgesSkyH.AGES_SKY_CLOUD_REPROJECTION_BOX,
        HighQualityAp = (int)AgesSkyH.AGES_SKY_CLOUD_HIGH_QUALITY_AP,
        ShadowSnapToPixel = (int)AgesSkyH.AGES_SKY_CLOUD_SHADOW_SNAP_TO_PIXEL,
        SkyAoFiltering = (int)AgesSkyH.AGES_SKY_CLOUD_SKY_AO_FILTERING,
        EmptySpaceSkipping = (int)AgesSkyH.AGES_SKY_CLOUD_EMPTY_SPACE_SKIPPING,
    }

    [Flags]
    public enum LocalFogQualityFlags
    {
        IntoVolumetricFog = (int)AgesSkyH.AGES_SKY_LFOG_INTO_VOLUMETRIC_FOG,
        OnTranslucent = (int)AgesSkyH.AGES_SKY_LFOG_ON_TRANSLUCENT,
        HalfResolution = (int)AgesSkyH.AGES_SKY_LFOG_HALF_RESOLUTION,
    }

    /// <summary>Mirrors ages_sky_quality; defaults come from quality_preset.</summary>
    [Serializable]
    public sealed class SkyQualitySettings
    {
        public SkyFeatures features;
        public AtmosphereQualityFlags atmosphereFlags;
        [Header("Atmosphere look-up tables")]
        public uint transmittanceLutWidth;
        public uint transmittanceLutHeight;
        public uint multiScatteringLutWidth;
        public uint multiScatteringLutHeight;
        public uint skyViewLutWidth;
        public uint skyViewLutHeight;
        public uint apVolumeWidth;
        public uint apVolumeDepthSlices;
        [AgesUnit("km")] public float apVolumeDepthKm;
        public float apSampleCountMaxPerSlice;
        public float sampleCountMin;
        public float sampleCountMax;
        [AgesUnit("km")] public float distanceToSampleCountMaxKm;
        public float fastSkySampleCountMin;
        public float fastSkySampleCountMax;
        [AgesUnit("km")] public float fastSkyDistanceToSampleCountMaxKm;
        public float transmittanceLutSampleCount;
        public float multiScatteringLutSampleCount;
        [AgesUnit("km")] public float distantSkyLightAltitudeKm;
        [Header("Volumetric fog")]
        public FogQualityFlags fogFlags;
        [AgesUnit("px")] public uint fogGridPixelSize;
        public uint fogGridSizeZ;
        public float fogDepthDistributionScale;
        public float fogHistoryWeight;
        public uint fogHistoryMissSupersampleCount;
        public float fogInverseSquaredLightDistanceBiasScale;
        public float fogLightSoftFading;
        public float fogGridCenterOffsetFromDepthBuffer;
        public float fogOffsetThresholdToAcceptDepthBufferOffset;
        [Header("Clouds")]
        public CloudQualityFlags cloudFlags;
        public uint cloudRtMode;
        public uint cloudUpsamplingMode;
        public uint cloudSampleMinCount;
        public uint cloudSampleClampCount;
        public uint cloudStepSizeOnZeroConservativeDensity;
        [AgesUnit("km")] public float cloudDistanceToSampleMaxCountKm;
        public float cloudViewRaySampleMaxCount;
        public float cloudReflectionRaySampleMaxCount;
        public float cloudShadowViewRaySampleMaxCount;
        public float cloudShadowReflectionRaySampleMaxCount;
        public uint cloudShadowMapMaxResolution;
        [AgesUnit("km")] public float cloudShadowMapSnapLengthKm;
        public float cloudShadowMapRaySampleMaxCount;
        public float cloudShadowMapRaySampleHorizonMultiplier;
        [AgesUnit("km")] public float cloudShadowMapLightDistanceOverrideKm;
        public uint cloudShadowMapSpatialFiltering;
        public float cloudShadowTemporalNewFrameWeight;
        [AgesUnit("°")] public float cloudShadowTemporalCutHistoryDeg;
        public uint cloudSkyAoMaxResolution;
        [AgesUnit("km")] public float cloudSkyAoSnapLengthKm;
        public uint cloudSkyAoTraceSampleCount;
        public float cloudUvNoiseSampleAcceptanceWeight;
        [AgesUnit("km")] public float cloudMinDistanceKmToEnableReprojection;
        [AgesUnit("km")] public float cloudMinDistanceKmToDisableDisocclusion;
        public float cloudLocalLightsShadowSampleCount;
        [Header("Local fog volumes")]
        public LocalFogQualityFlags localFogFlags;
        [AgesUnit("px")] public uint localFogTilePixelSize;
        public uint localFogTileMaxInstanceCount;
        [AgesUnit("m")] public float localFogGlobalStartDistanceM;
        public float localFogMaxDensityIntoVolumetricFog;
    }
}
