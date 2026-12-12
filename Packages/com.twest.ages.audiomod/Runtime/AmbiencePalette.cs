// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AudioMod
{
    [Serializable]
    public sealed class PaletteEntry
    {
        [Tooltip("Ambience layer started by this entry.")]
        public AmbienceLayer layer;
        [Tooltip("Volume multiplier for the layer, from 0 (silent) to 1 (full).")]
        public float volume = 1f;
        [Tooltip("Pitch multiplier for the layer; 1 is the original pitch.")]
        public float pitch = 1f;
        [Min(0f)] public float fadeIn = 1f;
        [Min(0f)] public float fadeOut = 1f;
    }

    /// <summary>The layers that start and stop together.</summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Ambience Palette", fileName = "Palette")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodAsset.png")]
    public sealed class AmbiencePalette : ScriptableObject
    {
        [Tooltip("Layers that start and stop together with this palette.")]
        public List<PaletteEntry> entries = new List<PaletteEntry>();
    }
}
