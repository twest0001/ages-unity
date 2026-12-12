// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AudioMod
{
    [Serializable]
    public sealed class PaletteEntry
    {
        public AmbienceLayer layer;
        public float volume = 1f;
        public float pitch = 1f;
        [Min(0f)] public float fadeIn = 1f;
        [Min(0f)] public float fadeOut = 1f;
    }

    /// <summary>The layers that start and stop together.</summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Ambience Palette", fileName = "Palette")]
    public sealed class AmbiencePalette : ScriptableObject
    {
        public List<PaletteEntry> entries = new List<PaletteEntry>();
    }
}
