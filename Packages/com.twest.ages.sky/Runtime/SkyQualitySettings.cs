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
        [Tooltip("Point and spot lights scatter in the volumetric fog. The Unity renderer does not draw this yet; the clouds use Cloud Local Lights instead.")]
        LocalLights = (int)AgesSkyH.AGES_SKY_VFOG_LOCAL_LIGHTS,
        [Tooltip("Shadows for those lights. Has no effect until the fog uses point and spot lights.")]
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
        [Tooltip("Sky features that are turned on, such as atmosphere, fog, clouds and cloud shadows.")]
        [AgesFlags] public SkyFeatures features;
        [Tooltip("Atmosphere quality options, such as the fast sky lookup, high quality multiple scattering and per-pixel noise.")]
        [AgesFlags] public AtmosphereQualityFlags atmosphereFlags;
        [Header("Atmosphere look-up tables")]
        [Tooltip("Width in texels of the transmittance lookup table; larger is more accurate and costs more memory.")]
        public uint transmittanceLutWidth;
        [Tooltip("Height in texels of the transmittance lookup table.")]
        public uint transmittanceLutHeight;
        [Tooltip("Width in texels of the multiple scattering lookup table.")]
        public uint multiScatteringLutWidth;
        [Tooltip("Height in texels of the multiple scattering lookup table.")]
        public uint multiScatteringLutHeight;
        [Tooltip("Width in texels of the sky view lookup table.")]
        public uint skyViewLutWidth;
        [Tooltip("Height in texels of the sky view lookup table.")]
        public uint skyViewLutHeight;
        [Tooltip("Width and height in texels of the aerial perspective volume.")]
        public uint apVolumeWidth;
        [Tooltip("Number of depth slices in the aerial perspective volume; more slices are smoother over distance.")]
        public uint apVolumeDepthSlices;
        [Tooltip("Distance in kilometres the aerial perspective volume reaches.")]
        [AgesUnit("km")] public float apVolumeDepthKm;
        [Tooltip("Most samples spent on each aerial perspective slice.")]
        public float apSampleCountMaxPerSlice;
        [Tooltip("Fewest samples per ray when tracing the sky; higher is smoother but slower.")]
        public float sampleCountMin;
        [Tooltip("Most samples per ray when tracing the sky; higher is smoother but slower.")]
        public float sampleCountMax;
        [Tooltip("Distance in kilometres at which the sample count reaches its maximum.")]
        [AgesUnit("km")] public float distanceToSampleCountMaxKm;
        [Tooltip("Fewest samples per ray for the fast sky lookup.")]
        public float fastSkySampleCountMin;
        [Tooltip("Most samples per ray for the fast sky lookup.")]
        public float fastSkySampleCountMax;
        [Tooltip("Distance in kilometres at which the fast sky lookup reaches its maximum sample count.")]
        [AgesUnit("km")] public float fastSkyDistanceToSampleCountMaxKm;
        [Tooltip("Samples per ray used to build the transmittance lookup table.")]
        public float transmittanceLutSampleCount;
        [Tooltip("Samples per ray used to build the multiple scattering lookup table.")]
        public float multiScatteringLutSampleCount;
        [Tooltip("Altitude in kilometres of the distant sky light, when it is enabled.")]
        [AgesUnit("km")] public float distantSkyLightAltitudeKm;
        [Header("Volumetric fog")]
        [Tooltip("Volumetric fog quality options, such as temporal reprojection, jitter, emissive light and local lights.")]
        [AgesFlags] public FogQualityFlags fogFlags;
        [Tooltip("Size in pixels of one cell of the volumetric fog grid; smaller is sharper but slower.")]
        [AgesUnit("px")] public uint fogGridPixelSize;
        [Tooltip("Number of depth slices in the volumetric fog grid.")]
        public uint fogGridSizeZ;
        [Tooltip("How the fog grid slices are spread over depth; higher puts more slices near the camera.")]
        public float fogDepthDistributionScale;
        [Tooltip("Weight of the previous frame in the temporal blend; higher is smoother but ghosts more.")]
        public float fogHistoryWeight;
        [Tooltip("Extra samples used where the previous frame has no valid data.")]
        public uint fogHistoryMissSupersampleCount;
        [Tooltip("Scale on the bias that keeps local lights from over-brightening the fog near them.")]
        public float fogInverseSquaredLightDistanceBiasScale;
        [Tooltip("How softly local lights fade out at the edge of their range in the fog.")]
        public float fogLightSoftFading;
        [Tooltip("Offset of the fog grid center from the depth buffer.")]
        public float fogGridCenterOffsetFromDepthBuffer;
        [Tooltip("Largest depth buffer offset the fog grid accepts.")]
        public float fogOffsetThresholdToAcceptDepthBufferOffset;
        [Header("Clouds")]
        [Tooltip("Cloud quality options, such as aerial perspective, local lights, empty space skipping and reprojection.")]
        [AgesFlags] public CloudQualityFlags cloudFlags;
        [Tooltip("Ray tracing mode used for clouds.")]
        public uint cloudRtMode;
        [Tooltip("Mode used to upsample the cloud image to full resolution.")]
        public uint cloudUpsamplingMode;
        [Tooltip("Fewest samples taken along each cloud ray.")]
        public uint cloudSampleMinCount;
        [Tooltip("Largest number of samples a cloud ray may take.")]
        public uint cloudSampleClampCount;
        [Tooltip("Step size used where the conservative density is zero.")]
        public uint cloudStepSizeOnZeroConservativeDensity;
        [Tooltip("Distance in kilometres at which the cloud sample count reaches its maximum.")]
        [AgesUnit("km")] public float cloudDistanceToSampleMaxCountKm;
        [Tooltip("Most samples per cloud view ray; higher is smoother but slower.")]
        public float cloudViewRaySampleMaxCount;
        [Tooltip("Most samples per cloud ray in reflections.")]
        public float cloudReflectionRaySampleMaxCount;
        [Tooltip("Most samples per view ray when tracing cloud shadows.")]
        public float cloudShadowViewRaySampleMaxCount;
        [Tooltip("Most samples per ray for cloud shadows in reflections.")]
        public float cloudShadowReflectionRaySampleMaxCount;
        [Tooltip("Largest resolution in texels of the cloud shadow map.")]
        public uint cloudShadowMapMaxResolution;
        [Tooltip("Distance in kilometres the cloud shadow map position snaps to, to reduce shimmer as the camera moves.")]
        [AgesUnit("km")] public float cloudShadowMapSnapLengthKm;
        [Tooltip("Most samples per ray in the cloud shadow map.")]
        public float cloudShadowMapRaySampleMaxCount;
        [Tooltip("Multiplier on the cloud shadow map samples near the horizon.")]
        public float cloudShadowMapRaySampleHorizonMultiplier;
        [Tooltip("Overrides the distance of the light used for the cloud shadow map, in kilometres; 0 uses the default.")]
        [AgesUnit("km")] public float cloudShadowMapLightDistanceOverrideKm;
        [Tooltip("Amount of spatial filtering applied to the cloud shadow map.")]
        public uint cloudShadowMapSpatialFiltering;
        [Tooltip("Weight of the new frame in the temporal blend of cloud shadows; lower is smoother but lags.")]
        public float cloudShadowTemporalNewFrameWeight;
        [Tooltip("Change of the light direction in degrees above which the cloud shadow history is discarded.")]
        [AgesUnit("°")] public float cloudShadowTemporalCutHistoryDeg;
        [Tooltip("Largest resolution in texels of the cloud sky occlusion map.")]
        public uint cloudSkyAoMaxResolution;
        [Tooltip("Distance in kilometres the cloud sky occlusion map position snaps to.")]
        [AgesUnit("km")] public float cloudSkyAoSnapLengthKm;
        [Tooltip("Number of samples per ray used for cloud sky occlusion.")]
        public uint cloudSkyAoTraceSampleCount;
        [Tooltip("How readily the noise-offset cloud samples are accepted when reprojecting.")]
        public float cloudUvNoiseSampleAcceptanceWeight;
        [Tooltip("Clouds closer than this distance in kilometres are not reprojected.")]
        [AgesUnit("km")] public float cloudMinDistanceKmToEnableReprojection;
        [Tooltip("Beyond this distance in kilometres, disocclusion handling is turned off.")]
        [AgesUnit("km")] public float cloudMinDistanceKmToDisableDisocclusion;
        [Tooltip("Number of samples used for shadows of local lights in the clouds.")]
        public float cloudLocalLightsShadowSampleCount;
        [Header("Local fog volumes")]
        [Tooltip("Local fog volume quality options: add into volumetric fog, draw on translucent surfaces, half resolution.")]
        [AgesFlags] public LocalFogQualityFlags localFogFlags;
        [Tooltip("Size in pixels of one screen tile used to sort local fog volumes.")]
        [AgesUnit("px")] public uint localFogTilePixelSize;
        [Tooltip("Most local fog volumes that can touch one screen tile.")]
        public uint localFogTileMaxInstanceCount;
        [Tooltip("Distance in meters from the camera at which global local fog starts.")]
        [AgesUnit("m")] public float localFogGlobalStartDistanceM;
        [Tooltip("Largest density of a local fog volume that is added into the volumetric fog.")]
        public float localFogMaxDensityIntoVolumetricFog;
    }
}
