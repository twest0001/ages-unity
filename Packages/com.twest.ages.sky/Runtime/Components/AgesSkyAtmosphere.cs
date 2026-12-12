// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Sky.Components
{
    /// <summary>The planet and its atmosphere. One per scene; the first enabled one is used.</summary>
    [ExecuteAlways, DisallowMultipleComponent]
    [AddComponentMenu("AGES/Sky/Sky Atmosphere")]
    [Icon("Packages/com.twest.ages.sky/Editor/Icons/AgesSkyAtmosphere.png")]
    [HelpURL("Packages/com.twest.ages.sky/Documentation~/index.md")]
    public sealed class AgesSkyAtmosphere : SkyBehaviour
    {
        public SkyAtmosphereSettings settings = new SkyAtmosphereSettings();

        protected override bool LoadDefaults() => SkySystem.Defaults(settings);

        void OnEnable()
        {
            EnsureDefaults();
            SkyRegistry<AgesSkyAtmosphere>.Add(this);
            MarkDirty();
        }

        void OnDisable() => SkyRegistry<AgesSkyAtmosphere>.Remove(this);
    }
}
