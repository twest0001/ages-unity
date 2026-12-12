// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Serialized parameter blocks. They hold physical units and no default values: every
// default comes from the native library (default_*, quality_preset), and the library
// validates and clamps what it is given.
using System;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Sky
{
    public enum PlanetPlacement
    {
        [InspectorName("Ground at world origin")] TopAtOrigin = AgesSkyH.AGES_SKY_PLANET_TOP_AT_ORIGIN,
        [InspectorName("Ground at this transform")] TopAtTransform = AgesSkyH.AGES_SKY_PLANET_TOP_AT_POSITION,
        [InspectorName("Planet centre at this transform")] CentreAtTransform = AgesSkyH.AGES_SKY_PLANET_CENTER_AT_POSITION,
    }

    [Flags]
    public enum AtmosphereFlags
    {
        Holdout = (int)AgesSkyH.AGES_SKY_ATMOSPHERE_HOLDOUT,
        RenderInMainView = (int)AgesSkyH.AGES_SKY_ATMOSPHERE_RENDER_IN_MAIN,
    }

    [Serializable]
    public sealed class SkyAtmosphereSettings
    {
        [Tooltip("Where the planet sits relative to the scene.")]
        public PlanetPlacement placement;
        public AtmosphereFlags flags;
        [Header("Planet"), AgesUnit("km"), Tooltip("Planet radius at ground level.")]
        public float groundRadiusKm;
        [AgesUnit("km"), Tooltip("Thickness of the atmosphere above the ground.")]
        public float atmosphereHeightKm;
        [Tooltip("Ground colour that bounces light back into the sky.")]
        public Color groundAlbedo;
        [Header("Rayleigh (air molecules)")]
        [Tooltip("Colour of molecular scattering; multiplied by the scale.")]
        public Color rayleighScattering;
        [AgesUnit("1/km")]
        public float rayleighScatteringScalePerKm;
        [AgesUnit("km"), Tooltip("Altitude at which density falls to 1/e.")]
        public float rayleighExponentialDistributionKm;
        [Header("Mie (haze and aerosols)")]
        public Color mieScattering;
        [AgesUnit("1/km")]
        public float mieScatteringScalePerKm;
        public Color mieAbsorption;
        [AgesUnit("1/km")]
        public float mieAbsorptionScalePerKm;
        [Tooltip("Forward-scattering bias of haze (Henyey-Greenstein g).")]
        public float mieAnisotropy;
        [AgesUnit("km")]
        public float mieExponentialDistributionKm;
        [Header("Absorption (ozone layer)")]
        public Color absorption;
        [AgesUnit("1/km")]
        public float absorptionScalePerKm;
        [AgesUnit("km")]
        public float absorptionTipAltitudeKm;
        public float absorptionTipValue;
        [AgesUnit("km")]
        public float absorptionWidthKm;
        [Header("Art direction")]
        [Tooltip("Multiplies the sky's luminance only.")]
        public Color skyLuminanceFactor;
        [Tooltip("Multiplies the sky and the aerial perspective.")]
        public Color skyAndApLuminanceFactor;
        [Tooltip("Stretches aerial perspective over distance.")]
        public float aerialPerspectiveViewDistanceScale;
        [AgesUnit("km"), Tooltip("No aerial perspective closer than this.")]
        public float aerialPerspectiveStartDepthKm;
        [Tooltip("How much the atmosphere lights the height fog.")]
        public float heightFogContribution;
        [AgesUnit("°"), Tooltip("Clamp of the sun elevation used for transmittance.")]
        public float transmittanceMinLightElevationDeg;
        [Header("Quality")]
        [Tooltip("Energy kept by multiple scattering (1 = physical).")]
        public float multiScatteringFactor;
        public float traceSampleCountScale;
    }

    [Flags]
    public enum HeightFogFlags
    {
        VolumetricFog = (int)AgesSkyH.AGES_SKY_FOG_VOLUMETRIC,
        Holdout = (int)AgesSkyH.AGES_SKY_FOG_HOLDOUT,
        RenderInMainView = (int)AgesSkyH.AGES_SKY_FOG_RENDER_IN_MAIN,
        VisibleInReflections = (int)AgesSkyH.AGES_SKY_FOG_VISIBLE_IN_REFLECTIONS,
        VisibleInSkyCapture = (int)AgesSkyH.AGES_SKY_FOG_VISIBLE_IN_SKY_CAPTURE,
        InscatteringCubemap = (int)AgesSkyH.AGES_SKY_FOG_INSCATTERING_TEXTURE,
        OverrideLightColors = (int)AgesSkyH.AGES_SKY_FOG_OVERRIDE_LIGHT_COLORS,
        MatchVolumetricFog = (int)AgesSkyH.AGES_SKY_FOG_MATCH_VOLUMETRIC,
    }

    [Serializable]
    public sealed class SkyHeightFogSettings
    {
        public HeightFogFlags flags;
        [Header("First layer")]
        [AgesUnit("1/m"), Tooltip("Fog density at the fog's height (UE-style FogDensity is this × 10).")]
        public float densityPerM;
        [AgesUnit("1/m"), Tooltip("How fast the fog thins with altitude, base-2 (UE-style FogHeightFalloff is this × 10).")]
        public float heightFalloffPerM;
        [Header("Second layer")]
        [AgesUnit("1/m")]
        public float secondDensityPerM;
        [AgesUnit("1/m")]
        public float secondHeightFalloffPerM;
        [AgesUnit("m"), Tooltip("Height of the second layer above the first.")]
        public float secondHeightOffsetM;
        [Header("Colour")]
        [Tooltip("In-scattered colour of the fog.")]
        public Color inscatteringLuminance;
        [Tooltip("Largest opacity the fog may reach.")]
        public float maxOpacity;
        [Tooltip("How much the atmosphere colours the fog.")]
        public Color skyAtmosphereAmbientContributionColorScale;
        [Header("Directional in-scattering (toward the sun)")]
        public Color directionalInscatteringLuminance;
        public float directionalInscatteringExponent;
        [AgesUnit("m")]
        public float directionalInscatteringStartDistanceM;
        [Header("Distances")]
        [AgesUnit("m")]
        public float startDistanceM;
        [AgesUnit("m"), Tooltip("0 = no end.")]
        public float endDistanceM;
        [AgesUnit("m"), Tooltip("Nothing farther than this gets fog (0 = no cutoff).")]
        public float cutoffDistanceM;
        [Header("Inscattering cubemap")]
        [AgesUnit("°")]
        public float inscatteringTextureAngleDeg;
        public Color inscatteringTextureTint;
        [AgesUnit("m")]
        public float fullyDirectionalInscatteringDistanceM;
        [AgesUnit("m")]
        public float nonDirectionalInscatteringDistanceM;
        [Header("Sky light")]
        public float skyLightAffectsFogStrength;
        public float skyLightAffectsFogRoughness;
        [Header("Volumetric fog")]
        [Tooltip("Phase g of the volumetric fog: positive scatters toward the viewer looking at the light.")]
        public float volumetricScatteringDistribution;
        public Color volumetricAlbedo;
        public Color volumetricEmissive;
        public float volumetricExtinctionScale;
        [AgesUnit("m")]
        public float volumetricDistanceM;
        [AgesUnit("m")]
        public float volumetricStartDistanceM;
        [AgesUnit("m")]
        public float volumetricNearFadeInDistanceM;
        public float volumetricStaticLightingScatteringIntensity;
    }

    public enum CloudMaxDistanceMode
    {
        [InspectorName("From the cloud layer entry")] FromLayerEntry = AgesSkyH.AGES_SKY_CLOUD_MAX_FROM_LAYER_ENTRY,
        [InspectorName("From the camera")] FromCamera = AgesSkyH.AGES_SKY_CLOUD_MAX_FROM_CAMERA,
    }

    [Flags]
    public enum CloudFlags
    {
        PerSampleLightTransmittance = (int)AgesSkyH.AGES_SKY_CLOUDS_PER_SAMPLE_LIGHT_TRANSMITTANCE,
        Holdout = (int)AgesSkyH.AGES_SKY_CLOUDS_HOLDOUT,
        RenderInMainView = (int)AgesSkyH.AGES_SKY_CLOUDS_RENDER_IN_MAIN,
        VisibleInSkyCapture = (int)AgesSkyH.AGES_SKY_CLOUDS_VISIBLE_IN_SKY_CAPTURE,
    }

    [Serializable]
    public sealed class SkyCloudModelSettings
    {
        [Tooltip("Fraction of the sky covered.")]
        public float coverage;
        [AgesUnit("1/m"), Tooltip("Extinction at full density.")]
        public float densityPerM;
        [AgesUnit("tiles/km")]
        public float shapeNoiseTilesPerKm;
        [AgesUnit("tiles/km")]
        public float detailNoiseTilesPerKm;
        public float detailErosion;
        [AgesUnit("tiles/km")]
        public float coverageMapTilesPerKm;
        public float bottomSoftness;
        public float topSoftness;
        public float anvilBias;
        [AgesUnit("m/s")]
        public Vector3 windVelocityMPerS;
        public Color albedo;
        public Color emissive;
        public float phaseG;
        public float phaseG2;
        public float phaseBlend;
        public float msScatteringFactor;
        public float msExtinctionFactor;
        public float msPhaseFactor;
        public uint seed;
    }

    [Serializable]
    public sealed class SkyCloudSettings
    {
        public CloudFlags flags;
        [Header("Layer")]
        [AgesUnit("km")]
        public float layerBottomAltitudeKm;
        [AgesUnit("km")]
        public float layerHeightKm;
        public SkyCloudModelSettings model = new SkyCloudModelSettings();
        [Header("Tracing")]
        [AgesUnit("km")]
        public float tracingStartMaxDistanceKm;
        [AgesUnit("km")]
        public float tracingStartDistanceFromCameraKm;
        public CloudMaxDistanceMode tracingMaxDistanceMode;
        [AgesUnit("km")]
        public float tracingMaxDistanceKm;
        [AgesUnit("km"), Tooltip("Used only without an atmosphere.")]
        public float planetRadiusKm;
        public Color groundAlbedo;
        public float skyLightCloudBottomOcclusion;
        public float viewSampleCountScale;
        public float reflectionViewSampleCountScale;
        public float shadowViewSampleCountScale;
        public float shadowReflectionViewSampleCountScale;
        [AgesUnit("km")]
        public float shadowTracingDistanceKm;
        public float stopTracingTransmittanceThreshold;
        [Header("Aerial perspective on clouds")]
        [AgesUnit("km")]
        public float apRayleighStartDistanceKm;
        [AgesUnit("km")]
        public float apRayleighFadeDistanceKm;
        [AgesUnit("km")]
        public float apMieStartDistanceKm;
        [AgesUnit("km")]
        public float apMieFadeDistanceKm;
    }

    [Flags]
    public enum SkyLightFlags
    {
        Enabled = (int)AgesSkyH.AGES_SKY_LIGHT_ENABLED,
        CastCloudShadows = (int)AgesSkyH.AGES_SKY_LIGHT_CAST_CLOUD_SHADOWS,
        PerPixelTransmittance = (int)AgesSkyH.AGES_SKY_LIGHT_PER_PIXEL_TRANSMITTANCE,
        CloudsReceiveShadowMap = (int)AgesSkyH.AGES_SKY_LIGHT_CLOUD_RECEIVE_SHADOWMAP,
        DrivesFogInscattering = (int)AgesSkyH.AGES_SKY_LIGHT_FOG_SUN,
    }

    [Serializable]
    public sealed class SkyLightSettings
    {
        public SkyLightFlags flags;
        [AgesUnit("lx"), Tooltip("Illuminance above the atmosphere. 10 matches the default URP exposure; a physical sun is about 120 000.")]
        public float illuminanceLux;
        [Tooltip("Colour of the light outside the atmosphere.")]
        public Color color;
        [AgesUnit("°"), Tooltip("Half the apparent diameter of the disc (the sun: 0.2679).")]
        public float discHalfApexAngleDeg;
        public Color discColorScale;
        [Header("Cloud shadows")]
        public float cloudShadowStrength;
        public float cloudShadowOnAtmosphereStrength;
        public float cloudShadowOnSurfaceStrength;
        [AgesUnit("km")]
        public float cloudShadowExtentKm;
        public float cloudShadowMapResolutionScale;
        public float cloudShadowRaySampleCountScale;
        public float cloudShadowDepthBias;
        public Color cloudScatteredLuminanceScale;
    }

    [Serializable]
    public sealed class SkyFogVolumeSettings
    {
        [Tooltip("Extinction of the spherical part, relative to the volume.")]
        public float radialDensity;
        [Tooltip("Extinction of the height-fog part, relative to the volume.")]
        public float heightDensity;
        public float heightFalloff;
        [Tooltip("Height of the height-fog part's base, in unit-sphere units (-2..2).")]
        public float heightOffset;
        public float phaseG;
        public Color albedo;
        public Color emissive;
        [AgesUnit("m")]
        public float startDistanceM;
        [Tooltip("Higher draws later (-127..127).")]
        public int sortPriority;
    }
}
