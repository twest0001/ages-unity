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
        [InspectorName("Planet center at this transform")] CentreAtTransform = AgesSkyH.AGES_SKY_PLANET_CENTER_AT_POSITION,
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
        [Tooltip("Atmosphere options: render as a holdout, or only in the main view.")]
        [AgesFlags] public AtmosphereFlags flags;
        [Header("Planet"), AgesUnit("km"), Tooltip("Planet radius at ground level.")]
        public float groundRadiusKm;
        [AgesUnit("km"), Tooltip("Thickness of the atmosphere above the ground.")]
        public float atmosphereHeightKm;
        [Tooltip("Ground color that bounces light back into the sky.")]
        public Color groundAlbedo;
        [Header("Rayleigh (air molecules)")]
        [Tooltip("Color of molecular scattering; multiplied by the scale.")]
        public Color rayleighScattering;
        [AgesUnit("1/km")]
        [Tooltip("Strength of molecular scattering per kilometre; higher gives a denser, bluer sky.")]
        public float rayleighScatteringScalePerKm;
        [AgesUnit("km"), Tooltip("Altitude at which density falls to 1/e.")]
        public float rayleighExponentialDistributionKm;
        [Header("Mie (haze and aerosols)")]
        [Tooltip("Color of haze scattering; multiplied by the scale below.")]
        public Color mieScattering;
        [AgesUnit("1/km")]
        [Tooltip("Strength of haze scattering per kilometre; higher gives a hazier sky.")]
        public float mieScatteringScalePerKm;
        [Tooltip("Color of haze absorption; multiplied by the scale below.")]
        public Color mieAbsorption;
        [AgesUnit("1/km")]
        [Tooltip("Strength of haze absorption per kilometre; higher darkens the haze.")]
        public float mieAbsorptionScalePerKm;
        [Tooltip("Forward-scattering bias of haze (Henyey-Greenstein g).")]
        public float mieAnisotropy;
        [AgesUnit("km")]
        [Tooltip("Altitude in kilometres at which haze density falls to 1/e; lower keeps haze closer to the ground.")]
        public float mieExponentialDistributionKm;
        [Header("Absorption (ozone layer)")]
        [Tooltip("Color the ozone layer absorbs; multiplied by the scale below.")]
        public Color absorption;
        [AgesUnit("1/km")]
        [Tooltip("Strength of ozone absorption per kilometre.")]
        public float absorptionScalePerKm;
        [AgesUnit("km")]
        [Tooltip("Altitude in kilometres where the ozone layer is densest.")]
        public float absorptionTipAltitudeKm;
        [Tooltip("Ozone density at the layer's peak.")]
        public float absorptionTipValue;
        [AgesUnit("km")]
        [Tooltip("Width in kilometres of the ozone layer.")]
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
        [Tooltip("Multiplier on the number of samples used to trace the atmosphere; higher is smoother but slower.")]
        public float traceSampleCountScale;
    }

    [Flags]
    public enum HeightFogFlags
    {
        VolumetricFog = (int)AgesSkyH.AGES_SKY_FOG_VOLUMETRIC,
        Holdout = (int)AgesSkyH.AGES_SKY_FOG_HOLDOUT,
        RenderInMainView = (int)AgesSkyH.AGES_SKY_FOG_RENDER_IN_MAIN,
        VisibleInReflections = (int)AgesSkyH.AGES_SKY_FOG_VISIBLE_IN_REFLECTIONS,
        [Tooltip("Kept for the library: the ambient and reflection capture of this renderer does not include clouds, so this has no effect here.")]
        VisibleInSkyCapture = (int)AgesSkyH.AGES_SKY_FOG_VISIBLE_IN_SKY_CAPTURE,
        InscatteringCubemap = (int)AgesSkyH.AGES_SKY_FOG_INSCATTERING_TEXTURE,
        OverrideLightColors = (int)AgesSkyH.AGES_SKY_FOG_OVERRIDE_LIGHT_COLORS,
        MatchVolumetricFog = (int)AgesSkyH.AGES_SKY_FOG_MATCH_VOLUMETRIC,
    }

    [Serializable]
    public sealed class SkyHeightFogSettings
    {
        [Tooltip("Height fog options: volumetric fog, holdout, main view only, visibility in reflections and sky captures, and light overrides.")]
        [AgesFlags] public HeightFogFlags flags;
        [Header("First layer")]
        [AgesUnit("1/m"), Tooltip("Fog density at the fog's height (UE-style FogDensity is this × 10).")]
        public float densityPerM;
        [AgesUnit("1/m"), Tooltip("How fast the fog thins with altitude, base-2 (UE-style FogHeightFalloff is this × 10).")]
        public float heightFalloffPerM;
        [Header("Second layer")]
        [AgesUnit("1/m")]
        [Tooltip("Density of the second fog layer per meter.")]
        public float secondDensityPerM;
        [AgesUnit("1/m")]
        [Tooltip("How fast the second fog layer thins with altitude, per meter.")]
        public float secondHeightFalloffPerM;
        [AgesUnit("m"), Tooltip("Height of the second layer above the first.")]
        public float secondHeightOffsetM;
        [Header("Colour")]
        [Tooltip("In-scattered color of the fog.")]
        public Color inscatteringLuminance;
        [Tooltip("Largest opacity the fog may reach.")]
        public float maxOpacity;
        [Tooltip("How much the atmosphere colors the fog.")]
        public Color skyAtmosphereAmbientContributionColorScale;
        [Header("Directional in-scattering (toward the sun)")]
        [Tooltip("Color of fog light scattered toward the sun.")]
        public Color directionalInscatteringLuminance;
        [Tooltip("How tightly the sun's fog glow focuses toward the sun; higher gives a smaller glow.")]
        public float directionalInscatteringExponent;
        [AgesUnit("m")]
        [Tooltip("Distance in meters from the camera at which the sun glow starts.")]
        public float directionalInscatteringStartDistanceM;
        [Header("Distances")]
        [AgesUnit("m")]
        [Tooltip("Distance in meters from the camera at which fog starts.")]
        public float startDistanceM;
        [AgesUnit("m"), Tooltip("0 = no end.")]
        public float endDistanceM;
        [AgesUnit("m"), Tooltip("Nothing farther than this gets fog (0 = no cutoff).")]
        public float cutoffDistanceM;
        [Header("Inscattering cubemap")]
        [AgesUnit("°")]
        [Tooltip("Angle in degrees by which the in-scattering cubemap is rotated.")]
        public float inscatteringTextureAngleDeg;
        [Tooltip("Color multiplied with the in-scattering cubemap.")]
        public Color inscatteringTextureTint;
        [AgesUnit("m")]
        [Tooltip("Distance in meters beyond which in-scattering follows the cubemap fully.")]
        public float fullyDirectionalInscatteringDistanceM;
        [AgesUnit("m")]
        [Tooltip("Distance in meters below which in-scattering ignores the cubemap direction.")]
        public float nonDirectionalInscatteringDistanceM;
        [Header("Sky light")]
        [Tooltip("How strongly the sky light's color affects the fog.")]
        public float skyLightAffectsFogStrength;
        [Tooltip("How blurred the sky light reflection is when it colors the fog.")]
        public float skyLightAffectsFogRoughness;
        [Header("Volumetric fog")]
        [Tooltip("Phase g of the volumetric fog: positive scatters toward the viewer looking at the light.")]
        public float volumetricScatteringDistribution;
        [Tooltip("Color the volumetric fog reflects, its albedo.")]
        public Color volumetricAlbedo;
        [Tooltip("Light the volumetric fog emits on its own.")]
        public Color volumetricEmissive;
        [Tooltip("Multiplier on the volumetric fog's density.")]
        public float volumetricExtinctionScale;
        [AgesUnit("m")]
        [Tooltip("Distance in meters from the camera covered by volumetric fog; farther fog uses the normal height fog.")]
        public float volumetricDistanceM;
        [AgesUnit("m")]
        [Tooltip("Distance in meters from the camera at which volumetric fog starts.")]
        public float volumetricStartDistanceM;
        [AgesUnit("m")]
        [Tooltip("Distance in meters over which volumetric fog fades in near the camera.")]
        public float volumetricNearFadeInDistanceM;
        [Tooltip("Strength of scattering from static lighting inside the volumetric fog.")]
        public float volumetricStaticLightingScatteringIntensity;

        // AGES additions with no native twin: applied by the Unity shaders on top of the library's fog.
        [Header("AGES: world boundary and horizon")]
        [NotNative, Tooltip("Extra fog anchored to the world: clear inside a box, thickening outside it (a map edge).")]
        public SkyFogBoundarySettings boundary = new SkyFogBoundarySettings();
        [NotNative, AgesUnit("°"), Range(0f, 30f)]
        [Tooltip("Clouds within this angle above the horizon fade into the ground fog at the same distance, so a high camera sees no hard line where the fogged ground meets crisp clouds (0 = off: clouds are fogged only along their own ray).")]
        public float cloudHorizonFadeDeg;
    }

    /// <summary>
    /// World-anchored fog around a play area: none inside a box, rising over <see cref="falloffM"/> outside it to
    /// <see cref="densityPerM"/>, thinning with height above the fog's base like the height fog. Evaluated per pixel
    /// along each view ray, so the wall of fog stays on the box wherever the camera is. The box is horizontal (world
    /// X and Z, Unity Y up); <see cref="SkyFogBoundary"/> evaluates the same fog on the CPU.
    /// </summary>
    [Serializable]
    public sealed class SkyFogBoundarySettings
    {
        [Tooltip("Turn the boundary fog on.")]
        public bool enabled;
        [AgesUnit("m"), Tooltip("Center of the clear area in world space (Y is ignored).")]
        public Vector3 center;
        [AgesUnit("m"), Tooltip("Half the size of the clear area along world X and Z.")]
        public Vector2 halfSizeM = new Vector2(500f, 500f);
        [AgesUnit("m"), Min(0.01f), Tooltip("Distance outside the box over which the fog rises to its full density.")]
        public float falloffM = 200f;
        [AgesUnit("1/m"), Min(0f), Tooltip("Full density outside the box at the fog's base height, per meter (extinction: 0.01 hides things about 300 m in).")]
        public float densityPerM = 0.01f;
        [AgesUnit("1/m"), Min(0f), Tooltip("How fast the boundary fog thins with height above the fog's base, base-2 (0 = a wall of the same density at every height).")]
        public float heightFalloffPerM = 0.01f;
        [Range(0f, 1f), Tooltip("Largest opacity the boundary fog may reach.")]
        public float maxOpacity = 1f;
        [Range(0f, 1f), Tooltip("Color of the boundary fog: 0 the height fog's in-scattering color, 1 the atmosphere's horizon color in the ray's direction, so the fog meets the sky above the horizon (and the horizon-faded clouds) without a darker band.")]
        public float horizonColor;
    }

    public enum CloudMaxDistanceMode
    {
        [InspectorName("From the cloud layer entry")] FromLayerEntry = AgesSkyH.AGES_SKY_CLOUD_MAX_FROM_LAYER_ENTRY,
        [InspectorName("From the camera")] FromCamera = AgesSkyH.AGES_SKY_CLOUD_MAX_FROM_CAMERA,
    }

    [Flags]
    public enum CloudFlags
    {
        [Tooltip("Compute the light reaching each sample through the cloud itself; sharper self-shadowing, slower.")]
        PerSampleLightTransmittance = (int)AgesSkyH.AGES_SKY_CLOUDS_PER_SAMPLE_LIGHT_TRANSMITTANCE,
        [Tooltip("Leave the clouds out of the color and keep them as a matte, to composite them elsewhere.")]
        Holdout = (int)AgesSkyH.AGES_SKY_CLOUDS_HOLDOUT,
        [Tooltip("Draw the clouds in the main (game and scene) view.")]
        RenderInMainView = (int)AgesSkyH.AGES_SKY_CLOUDS_RENDER_IN_MAIN,
        [Tooltip("Kept for the library: the ambient and reflection capture of this renderer does not include clouds, so this has no effect here.")]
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
        [Tooltip("How many times the cloud shape noise repeats per kilometre; higher gives smaller cloud shapes.")]
        public float shapeNoiseTilesPerKm;
        [AgesUnit("tiles/km")]
        [Tooltip("How many times the cloud detail noise repeats per kilometre; higher gives finer detail.")]
        public float detailNoiseTilesPerKm;
        [Tooltip("How strongly the detail noise erodes the cloud shapes; higher gives more ragged edges.")]
        public float detailErosion;
        [AgesUnit("tiles/km")]
        [Tooltip("How many times the coverage map repeats per kilometre; higher gives smaller patterns of cover.")]
        public float coverageMapTilesPerKm;
        [Tooltip("How softly the clouds fade out at their bottom.")]
        public float bottomSoftness;
        [Tooltip("How softly the clouds fade out at their top.")]
        public float topSoftness;
        [Tooltip("Bias that widens cloud tops into an anvil shape.")]
        public float anvilBias;
        [AgesUnit("m/s")]
        [Tooltip("Speed in meters per second at which the cloud noise drifts, which moves the clouds.")]
        public Vector3 windVelocityMPerS;
        [Tooltip("Color the clouds reflect, their albedo.")]
        public Color albedo;
        [Tooltip("Light the clouds emit on their own.")]
        public Color emissive;
        [Tooltip("Main phase anisotropy of cloud scattering, -1 to 1; positive scatters toward the light.")]
        public float phaseG;
        [Tooltip("Second phase anisotropy of cloud scattering, -1 to 1; usually backward scattering.")]
        public float phaseG2;
        [Tooltip("Blend between the two phase values; 0 uses the first and 1 uses the second.")]
        public float phaseBlend;
        [Tooltip("Scale on the scattering of the multiple scattering approximation.")]
        public float msScatteringFactor;
        [Tooltip("Scale on the extinction of the multiple scattering approximation.")]
        public float msExtinctionFactor;
        [Tooltip("Scale on the phase function of the multiple scattering approximation.")]
        public float msPhaseFactor;
        [Tooltip("Random seed for the cloud noise; a different seed gives a different cloud pattern.")]
        public uint seed;
    }

    [Serializable]
    public sealed class SkyCloudSettings
    {
        [Tooltip("Cloud options: per-sample light transmittance, holdout, main view only, and visibility in sky captures.")]
        [AgesFlags] public CloudFlags flags;
        [Header("Layer")]
        [AgesUnit("km")]
        [Tooltip("Altitude in kilometres of the bottom of the cloud layer.")]
        public float layerBottomAltitudeKm;
        [AgesUnit("km")]
        [Tooltip("Thickness in kilometres of the cloud layer.")]
        public float layerHeightKm;
        [Tooltip("Look of the clouds: coverage, density, noise, color and scattering.")]
        public SkyCloudModelSettings model = new SkyCloudModelSettings();
        [Header("Tracing")]
        [AgesUnit("km")]
        [Tooltip("Largest distance in kilometres from the camera at which cloud tracing may start.")]
        public float tracingStartMaxDistanceKm;
        [AgesUnit("km")]
        [Tooltip("Distance in kilometres from the camera at which cloud tracing starts.")]
        public float tracingStartDistanceFromCameraKm;
        [Tooltip("Whether the maximum tracing distance is measured from where the view ray enters the cloud layer or from the camera.")]
        public CloudMaxDistanceMode tracingMaxDistanceMode;
        [AgesUnit("km")]
        [Tooltip("Longest distance in kilometres a view ray is traced through the clouds; lower is cheaper.")]
        public float tracingMaxDistanceKm;
        [AgesUnit("km"), Tooltip("Used only without an atmosphere.")]
        public float planetRadiusKm;
        [Tooltip("Ground color that bounces light back up into the clouds.")]
        public Color groundAlbedo;
        [Tooltip("How much the sky light is darkened by the bottom of the clouds.")]
        public float skyLightCloudBottomOcclusion;
        [Tooltip("Multiplier on the number of samples per view ray; higher is smoother but slower.")]
        public float viewSampleCountScale;
        [Tooltip("Multiplier on the samples per view ray for sky captures and reflections.")]
        public float reflectionViewSampleCountScale;
        [Tooltip("Multiplier on the samples per view ray for cloud shadows.")]
        public float shadowViewSampleCountScale;
        [Tooltip("Multiplier on the samples per ray for cloud shadows in reflections.")]
        public float shadowReflectionViewSampleCountScale;
        [AgesUnit("km")]
        [Tooltip("Distance in kilometres that shadow rays are traced through the clouds.")]
        public float shadowTracingDistanceKm;
        [Tooltip("Tracing stops once the remaining transmittance falls below this; higher is cheaper but cuts detail.")]
        public float stopTracingTransmittanceThreshold;
        [Header("Aerial perspective on clouds")]
        [AgesUnit("km")]
        [Tooltip("Distance in kilometres where Rayleigh aerial perspective starts on the clouds. 0 (the default, as in the original) starts it at the camera.")]
        public float apRayleighStartDistanceKm;
        [AgesUnit("km")]
        [Tooltip("Distance in kilometres over which Rayleigh aerial perspective fades in on the clouds. 0 (the default, as in the original) applies it fully at once.")]
        public float apRayleighFadeDistanceKm;
        [AgesUnit("km")]
        [Tooltip("Distance in kilometres where haze aerial perspective starts on the clouds. 0 (the default, as in the original) starts it at the camera.")]
        public float apMieStartDistanceKm;
        [AgesUnit("km")]
        [Tooltip("Distance in kilometres over which haze aerial perspective fades in on the clouds. 0 (the default, as in the original) applies it fully at once.")]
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
        [Tooltip("Sky light options: enabled, cloud shadows, per-pixel transmittance, cloud shadow map and fog in-scattering.")]
        [AgesFlags] public SkyLightFlags flags;
        [AgesUnit("lx"), Tooltip("Illuminance above the atmosphere. 10 matches the default URP exposure; a physical sun is about 120 000.")]
        public float illuminanceLux;
        [Tooltip("Color of the light outside the atmosphere.")]
        public Color color;
        [AgesUnit("°"), Tooltip("Half the apparent diameter of the disc (the sun: 0.2679).")]
        public float discHalfApexAngleDeg;
        [Tooltip("Color multiplier for the visible disc of the light, such as the sun.")]
        public Color discColorScale;
        [Header("Cloud shadows")]
        [Tooltip("Strength of the shadows the clouds cast; 0 turns them off and 1 is full strength.")]
        public float cloudShadowStrength;
        [Tooltip("Strength of cloud shadows on the atmosphere.")]
        public float cloudShadowOnAtmosphereStrength;
        [Tooltip("Strength of cloud shadows on surfaces.")]
        public float cloudShadowOnSurfaceStrength;
        [AgesUnit("km")]
        [Tooltip("Size in kilometres of the area covered by the cloud shadow map; larger covers more but has less detail.")]
        public float cloudShadowExtentKm;
        [Tooltip("Scale on the resolution of the cloud shadow map; higher is sharper but slower.")]
        public float cloudShadowMapResolutionScale;
        [Tooltip("Scale on the number of samples per ray in the cloud shadow map; higher is smoother but slower.")]
        public float cloudShadowRaySampleCountScale;
        [Tooltip("Bias that keeps surfaces from shadowing themselves with cloud shadows.")]
        public float cloudShadowDepthBias;
        [Tooltip("Color multiplier for light scattered by the clouds.")]
        public Color cloudScatteredLuminanceScale;
    }

    [Serializable]
    public sealed class SkyFogVolumeSettings
    {
        [Tooltip("Extinction of the spherical part, relative to the volume.")]
        public float radialDensity;
        [Tooltip("Extinction of the height-fog part, relative to the volume.")]
        public float heightDensity;
        [Tooltip("How fast the height-fog part of the volume thins with height.")]
        public float heightFalloff;
        [Tooltip("Height of the height-fog part's base, in unit-sphere units (-2..2).")]
        public float heightOffset;
        [Tooltip("Phase anisotropy of the fog, -1 to 1; positive scatters toward the light.")]
        public float phaseG;
        [Tooltip("Color the fog volume reflects, its albedo.")]
        public Color albedo;
        [Tooltip("Light the fog volume emits on its own.")]
        public Color emissive;
        [AgesUnit("m")]
        [Tooltip("Distance in meters from the camera at which the fog volume starts.")]
        public float startDistanceM;
        [Tooltip("Higher draws later (-127..127).")]
        public int sortPriority;
    }

    /// <summary>What the ambient fill adds to the sky capture (see <see cref="SkyAmbientFill"/>).</summary>
    [Serializable]
    public sealed class SkyAmbientFillSettings
    {
        [Tooltip("Add the fill. Off: the ambient is the clear-sky capture alone (black at night).")]
        public bool enabled = true;
        [Tooltip("Under cloud cover, replace the captured clear sky with overcast light through the clouds.")]
        public bool overcast = true;
        [Tooltip("Skylight from the scene's directional lights that are not atmosphere lights, such as a moon added as a plain light.")]
        public bool sceneLights = true;
        [Range(0f, 0.4f), Tooltip("Fraction of a light's normal illuminance the clear sky scatters onto the ground at high elevation (about 0.13 for a clear day).")]
        public float clearSkyScatter = 0.13f;
        [Range(0f, 1f), Tooltip("Ground albedo for the light bounced up from below the horizon.")]
        public float groundAlbedo = 0.15f;
        [AgesUnit("lx"), Min(0f), Tooltip("Night sky glow (airglow, stars) on the ground in real lux; about 0.002 on a clear moonless night. Scaled down with the 10 lux sun in fixed exposure.")]
        public float nightSkyLux = SkyAmbientFill.NightSkyLux;
    }
}
