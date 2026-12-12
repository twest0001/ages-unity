// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Sky.Components
{
    /// <summary>
    /// A spherical patch of fog: radius 5 m times the largest scale of the transform,
    /// with a height-fog part along the transform's own up axis.
    /// </summary>
    [ExecuteAlways]
    [AddComponentMenu("AGES/Sky/Local Fog Volume")]
    [Icon("Packages/com.twest.ages.sky/Editor/Icons/AgesLocalFogVolume.png")]
    [HelpURL("Packages/com.twest.ages.sky/Documentation~/index.md")]
    public sealed class AgesLocalFogVolume : SkyBehaviour
    {
        /// <summary>Radius in metres of a volume with scale 1.</summary>
        public const float BaseRadiusMeters = 5f;

        public SkyFogVolumeSettings settings = new SkyFogVolumeSettings();

        /// <summary>World radius in metres.</summary>
        public float RadiusMeters
        {
            get
            {
                var s = transform.lossyScale;
                return BaseRadiusMeters * Mathf.Max(Mathf.Abs(s.x), Mathf.Abs(s.y), Mathf.Abs(s.z));
            }
        }

        protected override bool LoadDefaults() => SkySystem.Defaults(settings);

        void OnEnable()
        {
            EnsureDefaults();
            SkyRegistry<AgesLocalFogVolume>.Add(this);
            MarkDirty();
        }

        void OnDisable() => SkyRegistry<AgesLocalFogVolume>.Remove(this);
    }
}
