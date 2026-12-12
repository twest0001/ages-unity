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

        public bool includeAtmosphere = true;
        public SkyAtmosphereSettings atmosphere = new SkyAtmosphereSettings();
        public bool includeFog = true;
        public SkyHeightFogSettings fog = new SkyHeightFogSettings();
        public bool includeClouds = true;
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
            if (includeFog && f != null) Copy(fog, f.settings, f);
            if (includeClouds && c != null) Copy(clouds, c.settings, c);
        }

        static void Copy(object from, object to, SkyBehaviour owner)
        {
            JsonUtility.FromJsonOverwrite(JsonUtility.ToJson(from), to);
            owner.MarkInitialised();
        }
    }
}
