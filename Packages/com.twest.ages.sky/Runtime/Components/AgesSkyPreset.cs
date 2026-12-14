// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Sky.Components
{
    /// <summary>An atmosphere, fog and cloud look in one asset, applied to a sky in one step.</summary>
    [CreateAssetMenu(menuName = "AGES/Sky/Preset", fileName = "SkyPreset")]
    [Icon("Packages/com.twest.ages.sky/Editor/Icons/AgesSkyPreset.png")]
    [HelpURL("Packages/com.twest.ages.sky/Documentation~/index.md")]
    public sealed class AgesSkyPreset : ScriptableObject
    {
        [Tooltip("The built-in look these values started from.")]
        public SkyPresetKind basedOn;

        [Tooltip("Apply the atmosphere settings of this preset.")]
        public bool includeAtmosphere = true;
        [Tooltip("Atmosphere values of the preset.")]
        public SkyAtmosphereSettings atmosphere = new SkyAtmosphereSettings();
        [Tooltip("Apply the height fog settings of this preset.")]
        public bool includeFog = true;
        [Tooltip("Height fog values of the preset.")]
        public SkyHeightFogSettings fog = new SkyHeightFogSettings();
        [Tooltip("Apply the cloud settings of this preset.")]
        public bool includeClouds = true;
        [Tooltip("Cloud values of the preset.")]
        public SkyCloudSettings clouds = new SkyCloudSettings();

        [SerializeField, HideInInspector] bool _filled;

        /// <summary>Replaces the values with the built-in look <see cref="basedOn"/>.</summary>
        public bool FillFromBuiltIn() => _filled = SkyPresets.Fill(basedOn, atmosphere, fog, clouds);

        public bool EnsureFilled() => _filled || FillFromBuiltIn();

        /// <summary>Marks values captured from a scene as final.</summary>
        public void MarkFilled() => _filled = true;

        void Reset() => FillFromBuiltIn();

        /// <summary>Copies the included blocks onto the scene's components.</summary>
        public void ApplyTo(AgesSkyAtmosphere a, AgesHeightFog f, AgesVolumetricClouds c)
        {
            EnsureFilled();
            if (includeAtmosphere && a != null) Copy(atmosphere, a.settings, a);
            if (includeFog && f != null)
            {
                // The world boundary belongs to the level (where its edge is), not to the look: keep the scene's.
                var boundary = f.settings.boundary;
                Copy(fog, f.settings, f);
                f.settings.boundary = boundary ?? new SkyFogBoundarySettings();
            }
            if (includeClouds && c != null) Copy(clouds, c.settings, c);
        }

        static void Copy(object from, object to, SkyBehaviour owner)
        {
            JsonUtility.FromJsonOverwrite(JsonUtility.ToJson(from), to);
            owner.MarkInitialised();
        }
    }
}
