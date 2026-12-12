// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.ScreenSpace
{
    /// <summary>
    /// One subsurface profile. The fields and defaults are those of
    /// ages_sslight_profile_desc; lengths are centimetres so values carry over.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Screen Space Lighting/Subsurface Profile", fileName = "AgesSubsurfaceProfile")]
    [Ages.EditorKit.AgesDefaultAsset("Subsurface")]
    [UnityEngine.Icon("Packages/com.twest.ages.sslight/Editor/Icons/AgesSslightAsset.png")]
    public sealed class AgesSubsurfaceProfile : ScriptableObject
    {
        [Tooltip("Color of the surface after light has scattered under it.")]
        public Color surfaceAlbedo = new Color(0.91058f, 0.338275f, 0.2718f);
        [Tooltip("Color of how far light travels under the surface for each color channel.")]
        public Color meanFreePathColor = new Color(1f, 0.1983f / 2.229f, 0.1607f / 2.229f);
        [Range(0.1f, 50f)] public float meanFreePathDistanceCm = 1.2f * 2.229f;
        [Range(0.1f, 50f)] public float worldUnitScale = 0.1f;
        [Range(0.1f, 1000f)] public float scatterRadiusCm = 1.2f;
        [Tooltip("Tint multiplied with the scattered light.")]
        public Color tint = Color.white;
        [Tooltip("Color of the light that scatters under the surface.")]
        public Color subsurfaceColor = new Color(0.48f, 0.41f, 0.28f);
        [Tooltip("Color of how scattered light fades out with distance.")]
        public Color falloffColor = new Color(1f, 0.37f, 0.3f);
        [Tooltip("Color of the light that bleeds at boundaries.")]
        public Color boundaryColorBleed = Color.white;
        [Tooltip("Tint of light that passes through thin parts.")]
        public Color transmissionTint = Color.white;
        [Range(0.01f, 100f)] public float extinctionScale = 1f;
        [Range(0.01f, 1f)] public float normalScale = 0.08f;
        [Range(0.01f, 1f)] public float scatteringDistribution = 0.93f;
        [Range(1f, 3f)] public float indexOfRefraction = 1.55f;
        [Range(0.5f, 2f)] public float roughness0 = 0.75f;
        [Range(0.5f, 2f)] public float roughness1 = 1.3f;
        [Range(0.1f, 0.9f)] public float lobeMix = 0.85f;
        [Tooltip("Use the Burley model for the scattering instead of the simpler one.")]
        public bool burley = true;
        [Tooltip("Use albedo and mean free path instead of the colors.")]
        public bool useMeanFreePath;

        /// <summary>This asset in the library's terms.</summary>
        public AgesSslightProfileDesc ToDesc()
        {
            static AgesVec3 V(Color c) => new AgesVec3 { x = c.r, y = c.g, z = c.b };
            return new AgesSslightProfileDesc
            {
                size = (uint)System.Runtime.CompilerServices.Unsafe.SizeOf<AgesSslightProfileDesc>(),
                version = AgesSslightH.AGES_SSLIGHT_PROFILE_VERSION,
                surface_albedo = V(surfaceAlbedo),
                mean_free_path_color = V(meanFreePathColor),
                mean_free_path_distance_cm = meanFreePathDistanceCm,
                world_unit_scale = worldUnitScale,
                scatter_radius_cm = scatterRadiusCm,
                tint = V(tint),
                subsurface_color = V(subsurfaceColor),
                falloff_color = V(falloffColor),
                boundary_color_bleed = V(boundaryColorBleed),
                transmission_tint = V(transmissionTint),
                extinction_scale = extinctionScale,
                normal_scale = normalScale,
                scattering_distribution = scatteringDistribution,
                ior = indexOfRefraction,
                roughness0 = roughness0,
                roughness1 = roughness1,
                lobe_mix = lobeMix,
                flags = (burley ? AgesSslightH.AGES_SSLIGHT_PROFILE_BURLEY : 0u)
                        | (useMeanFreePath ? AgesSslightH.AGES_SSLIGHT_PROFILE_MEAN_FREE_PATH : 0u),
            };
        }
    }
}
