// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Sky.Components
{
    /// <summary>
    /// The engine-wide quality knobs of the sky (what UE keeps in console variables), as
    /// an asset: a preset, optional edits, and per-platform replacements.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Sky/Quality", fileName = "SkyQuality")]
    [Icon("Packages/com.twest.ages.sky/Editor/Icons/AgesSkyQuality.png")]
    [HelpURL("Packages/com.twest.ages.sky/Documentation~/index.md")]
    [Ages.EditorKit.AgesDefaultAsset("Sky")]
    public sealed class AgesSkyQuality : ScriptableObject
    {
        [Tooltip("The preset these values started from.")]
        public SkyQualityPreset preset;
        [Tooltip("Off: the preset's values are used as they are. On: the values below.")]
        public bool customise;
        [Tooltip("Quality values used when custom values are on.")]
        public SkyQualitySettings settings = new SkyQualitySettings();

        [Serializable]
        public struct PlatformOverride
        {
            [Tooltip("Platform this replacement applies to.")]
            public RuntimePlatform platform;
            [Tooltip("Quality asset used on that platform.")]
            public AgesSkyQuality quality;
        }

        [Tooltip("Another quality asset to use instead on a platform.")]
        public List<PlatformOverride> platformOverrides = new List<PlatformOverride>();

        [NonSerialized] int _version;
        public int Version => _version;
        public void MarkDirty() => _version++;
        void OnValidate() => MarkDirty();

        /// <summary>This asset, or the one listed for the running platform.</summary>
        public AgesSkyQuality Resolve()
        {
            foreach (var o in platformOverrides)
                if (o.platform == Application.platform && o.quality != null)
                    return o.quality;
            return this;
        }
    }
}
