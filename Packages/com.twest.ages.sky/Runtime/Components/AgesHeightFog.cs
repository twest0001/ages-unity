// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Sky.Components
{
    /// <summary>
    /// Height fog with a volumetric (froxel) range near the camera. The transform's
    /// height is where the first layer's density applies.
    /// </summary>
    [ExecuteAlways, DisallowMultipleComponent]
    [AddComponentMenu("AGES/Sky/Height Fog")]
    [Icon("Packages/com.twest.ages.sky/Editor/Icons/AgesHeightFog.png")]
    [HelpURL("Packages/com.twest.ages.sky/Documentation~/index.md")]
    public sealed class AgesHeightFog : SkyBehaviour
    {
        public SkyHeightFogSettings settings = new SkyHeightFogSettings();

        [Tooltip("Optional cubemap that colours the fog by view direction.")]
        public Cubemap inscatteringCubemap;

        protected override bool LoadDefaults() => SkySystem.Defaults(settings);

        void OnEnable()
        {
            EnsureDefaults();
            SkyRegistry<AgesHeightFog>.Add(this);
            MarkDirty();
        }

        void OnDisable() => SkyRegistry<AgesHeightFog>.Remove(this);
    }
}
