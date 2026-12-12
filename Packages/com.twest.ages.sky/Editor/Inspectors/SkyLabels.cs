// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine.UIElements;

namespace Ages.Sky.Editor
{
    /// <summary>
    /// Short labels for the sky settings fields whose names are too long for the label column
    /// ("Tracing Start Max Distanc..."). The full name moves into the label's tooltip. Units
    /// are left out of the labels because every field already shows its unit after the value.
    /// </summary>
    public static class SkyLabels
    {
        /// <summary>Longest label that fits an inspector of normal width.</summary>
        public const int MaxLength = 24;

        // Field name to short label. Keep each value at MaxLength characters or fewer.
        static readonly Dictionary<string, string> Short = new Dictionary<string, string>
        {
            // Atmosphere
            { "rayleighScatteringScalePerKm", "Rayleigh Scale" },
            { "rayleighExponentialDistributionKm", "Rayleigh Falloff" },
            { "mieExponentialDistributionKm", "Haze Falloff" },
            { "skyAndApLuminanceFactor", "Sky + Haze Luminance" },
            { "aerialPerspectiveViewDistanceScale", "Haze View Distance" },
            { "aerialPerspectiveStartDepthKm", "Haze Start Depth" },
            { "transmittanceMinLightElevationDeg", "Min Light Elevation" },
            // Height fog
            { "skyAtmosphereAmbientContributionColorScale", "Atmosphere Ambient Tint" },
            { "directionalInscatteringLuminance", "Directional Luminance" },
            { "directionalInscatteringExponent", "Directional Exponent" },
            { "directionalInscatteringStartDistanceM", "Directional Start" },
            { "inscatteringTextureAngleDeg", "Cubemap Angle" },
            { "inscatteringTextureTint", "Cubemap Tint" },
            { "fullyDirectionalInscatteringDistanceM", "Fully Directional Dist" },
            { "nonDirectionalInscatteringDistanceM", "Non Directional Dist" },
            { "skyLightAffectsFogStrength", "Sky Light Strength" },
            { "skyLightAffectsFogRoughness", "Sky Light Roughness" },
            { "volumetricScatteringDistribution", "Scattering Phase" },
            { "volumetricExtinctionScale", "Extinction Scale" },
            { "volumetricStartDistanceM", "Volumetric Start" },
            { "volumetricNearFadeInDistanceM", "Near Fade In" },
            { "volumetricStaticLightingScatteringIntensity", "Static Light Scattering" },
            // Clouds
            { "tracingStartMaxDistanceKm", "Start Max Distance" },
            { "tracingStartDistanceFromCameraKm", "Start From Camera" },
            { "tracingMaxDistanceMode", "Max Distance From" },
            { "skyLightCloudBottomOcclusion", "Bottom Occlusion" },
            { "reflectionViewSampleCountScale", "Reflection Samples" },
            { "shadowViewSampleCountScale", "Shadow Samples" },
            { "shadowReflectionViewSampleCountScale", "Shadow Refl. Samples" },
            { "stopTracingTransmittanceThreshold", "Stop Transmittance" },
            { "apRayleighStartDistanceKm", "Rayleigh Start" },
            { "apRayleighFadeDistanceKm", "Rayleigh Fade" },
            { "cloudShadowOnAtmosphereStrength", "Atmosphere Shadow" },
            { "cloudShadowOnSurfaceStrength", "Surface Shadow" },
            { "cloudShadowMapResolutionScale", "Shadow Map Res Scale" },
            { "cloudShadowRaySampleCountScale", "Shadow Ray Samples" },
            { "cloudScatteredLuminanceScale", "Scattered Luminance" },
            // Quality
            { "multiScatteringLutWidth", "Multi Scatter Width" },
            { "multiScatteringLutHeight", "Multi Scatter Height" },
            { "apSampleCountMaxPerSlice", "Haze Samples / Slice" },
            { "fastSkySampleCountMin", "Fast Sky Min Samples" },
            { "fastSkySampleCountMax", "Fast Sky Max Samples" },
            { "transmittanceLutSampleCount", "Transmittance Samples" },
            { "multiScatteringLutSampleCount", "Multi Scatter Samples" },
            { "fogDepthDistributionScale", "Depth Distribution" },
            { "fogHistoryMissSupersampleCount", "History Miss Samples" },
            { "fogInverseSquaredLightDistanceBiasScale", "Light Distance Bias" },
            { "fogGridCenterOffsetFromDepthBuffer", "Grid Depth Offset" },
            { "fogOffsetThresholdToAcceptDepthBufferOffset", "Depth Offset Threshold" },
            { "cloudStepSizeOnZeroConservativeDensity", "Empty Space Step" },
            { "cloudViewRaySampleMaxCount", "View Max Samples" },
            { "cloudReflectionRaySampleMaxCount", "Reflection Max Samples" },
            { "cloudShadowViewRaySampleMaxCount", "Shadow View Max Samples" },
            { "cloudShadowReflectionRaySampleMaxCount", "Shadow Refl. Max Samples" },
            { "cloudShadowMapMaxResolution", "Shadow Map Max Res" },
            { "cloudShadowMapRaySampleMaxCount", "Shadow Map Max Samples" },
            { "cloudShadowMapRaySampleHorizonMultiplier", "Shadow Horizon Samples" },
            { "cloudShadowMapSpatialFiltering", "Shadow Map Filtering" },
            { "cloudShadowTemporalNewFrameWeight", "Shadow New Frame Weight" },
            { "cloudSkyAoMaxResolution", "Sky AO Max Res" },
            { "cloudSkyAoTraceSampleCount", "Sky AO Samples" },
            { "cloudUvNoiseSampleAcceptanceWeight", "UV Noise Acceptance" },
            { "cloudLocalLightsShadowSampleCount", "Local Light Shadows" },
            { "distanceToSampleCountMaxKm", "Max Samples Distance" },
            { "fastSkyDistanceToSampleCountMaxKm", "Fast Sky Max Distance" },
            { "distantSkyLightAltitudeKm", "Distant Light Altitude" },
            { "cloudDistanceToSampleMaxCountKm", "Max Samples Distance" },
            { "cloudShadowMapSnapLengthKm", "Shadow Map Snap" },
            { "cloudShadowMapLightDistanceOverrideKm", "Shadow Light Distance" },
            { "cloudShadowTemporalCutHistoryDeg", "Shadow History Cut" },
            { "cloudMinDistanceKmToEnableReprojection", "Reprojection Min Dist" },
            { "cloudMinDistanceKmToDisableDisocclusion", "Disocclusion Min Dist" },
            { "localFogTilePixelSize", "Tile Size" },
            { "localFogGlobalStartDistanceM", "Global Start Distance" },
            { "localFogTileMaxInstanceCount", "Max Volumes Per Tile" },
            { "localFogMaxDensityIntoVolumetricFog", "Max Density In Fog" },
        };

        /// <summary>The label for a serialized field name, or null if the default label fits.</summary>
        public static string For(string fieldName)
        {
            if (Short.TryGetValue(fieldName, out var s)) return s;
            // The unit is shown after the value, so it can leave the label.
            var shown = ObjectNames.NicifyVariableName(fieldName);
            foreach (var unit in Units)
                if (shown.EndsWith(unit, System.StringComparison.Ordinal))
                    return shown.Substring(0, shown.Length - unit.Length);
            return null;
        }

        static readonly string[] Units = { " Per Km", " Per M", " Km", " Deg", " M" };

        /// <summary>Every field name that has a short label.</summary>
        public static IEnumerable<string> Fields => Short.Keys;

        /// <summary>
        /// Relabels the property fields under <paramref name="root"/> now and whenever the
        /// layout changes (property fields build their children after they are bound).
        /// </summary>
        public static void Hook(VisualElement root)
        {
            root.RegisterCallback<GeometryChangedEvent>(_ => Relabel(root));
            root.schedule.Execute(() => Relabel(root)).StartingIn(50);
        }

        static void Relabel(VisualElement root)
        {
            root.Query<PropertyField>().ForEach(field =>
            {
                var path = field.bindingPath;
                if (string.IsNullOrEmpty(path)) return;
                int dot = path.LastIndexOf('.');
                var name = dot >= 0 ? path.Substring(dot + 1) : path;
                var shortLabel = For(name);
                if (shortLabel == null) return;
                var label = field.Q<Label>(className: "unity-base-field__label") ?? field.Q<Label>(className: "unity-property-field__label");
                if (label == null || label.text == shortLabel) return;
                var full = label.text;
                label.text = shortLabel;
                label.tooltip = string.IsNullOrEmpty(field.tooltip) ? full : full + "\n" + field.tooltip;
            });
        }
    }
}
