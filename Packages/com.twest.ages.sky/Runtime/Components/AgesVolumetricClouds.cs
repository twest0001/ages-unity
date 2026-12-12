// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Sky.Components
{
    /// <summary>A volumetric cloud layer with the AGES density model.</summary>
    [ExecuteAlways, DisallowMultipleComponent]
    [AddComponentMenu("AGES/Sky/Volumetric Clouds")]
    [Icon("Packages/com.twest.ages.sky/Editor/Icons/AgesVolumetricClouds.png")]
    [HelpURL("Packages/com.twest.ages.sky/Documentation~/index.md")]
    public sealed class AgesVolumetricClouds : SkyBehaviour
    {
        [Tooltip(SkyCloudQualityMap.NoiseTooltip)]
        public SkyCloudQuality cloudQuality = SkyCloudQuality.FromQualitySettings;
        [Range(0f, 1f), Tooltip(SkyCloudQualityMap.FilterTooltip)]
        public float noiseFilter = SkyCloudQualityMap.DefaultFilter;
        public SkyCloudSettings settings = new SkyCloudSettings();

        protected override bool LoadDefaults() => SkySystem.Defaults(settings);

        void OnEnable()
        {
            EnsureDefaults();
            SkyRegistry<AgesVolumetricClouds>.Add(this);
            MarkDirty();
        }

        void OnValidate() => MarkDirty();

        void OnDisable() => SkyRegistry<AgesVolumetricClouds>.Remove(this);
    }
}
