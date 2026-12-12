// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Sky
{
    public enum SkyPresetKind
    {
        [InspectorName("Earth, clear")] EarthClear,
        [InspectorName("Earth, hazy")] EarthHazy,
        [InspectorName("Mars-like")] MarsLike,
        [InspectorName("Foggy valley")] FoggyValley,
    }

    /// <summary>
    /// The built-in looks. Each starts from the library's defaults and changes a few
    /// values with numbers of our own, so no default is copied into this file.
    /// </summary>
    public static class SkyPresets
    {
        public static bool Fill(SkyPresetKind kind, SkyAtmosphereSettings atmosphere, SkyHeightFogSettings fog, SkyCloudSettings clouds)
        {
            if (!SkySystem.Defaults(atmosphere) || !SkySystem.Defaults(fog) || !SkySystem.Defaults(clouds)) return false;
            switch (kind)
            {
                case SkyPresetKind.EarthHazy:
                    atmosphere.mieScatteringScalePerKm *= 5f;
                    atmosphere.mieAbsorptionScalePerKm *= 4f;
                    atmosphere.mieAnisotropy = 0.72f;
                    atmosphere.mieExponentialDistributionKm *= 1.6f;
                    atmosphere.aerialPerspectiveViewDistanceScale = 2f;
                    fog.densityPerM = SkyHaze.LandscapeDensityPerM * 1.5f;
                    clouds.model.coverage = 0.6f;
                    break;
                case SkyPresetKind.MarsLike:
                    atmosphere.groundRadiusKm = 3390f;
                    atmosphere.atmosphereHeightKm = 100f;
                    atmosphere.groundAlbedo = new Color(0.55f, 0.35f, 0.22f);
                    // Thin gas, plenty of reddish dust that absorbs blue.
                    atmosphere.rayleighScattering = new Color(0.9f, 0.6f, 0.45f);
                    atmosphere.rayleighScatteringScalePerKm *= 0.1f;
                    atmosphere.rayleighExponentialDistributionKm = 11f;
                    atmosphere.mieScattering = new Color(1f, 0.82f, 0.62f);
                    atmosphere.mieScatteringScalePerKm *= 8f;
                    atmosphere.mieAbsorption = new Color(0.35f, 0.6f, 1f);
                    atmosphere.mieAbsorptionScalePerKm *= 8f;
                    atmosphere.mieAnisotropy = 0.7f;
                    atmosphere.mieExponentialDistributionKm = 10f;
                    atmosphere.absorptionScalePerKm = 0f;
                    clouds.model.coverage = 0.15f;
                    fog.densityPerM *= 0.25f;
                    break;
                case SkyPresetKind.FoggyValley:
                    atmosphere.mieScatteringScalePerKm *= 2f;
                    fog.densityPerM = 0.01f;
                    fog.heightFalloffPerM *= 3f;
                    fog.flags |= HeightFogFlags.VolumetricFog;
                    fog.volumetricAlbedo = Color.white;
                    fog.volumetricExtinctionScale = 1.5f;
                    fog.volumetricScatteringDistribution = 0.5f;
                    fog.volumetricDistanceM = 200f;
                    clouds.model.coverage = 0.35f;
                    break;
            }
            return true;
        }
    }
}
