// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Music
{
    /// <summary>A step sequencer pattern: rows of notes over up to 64 steps a page.</summary>
    [Icon("Packages/com.twest.ages.music/Editor/Icons/AgesPattern.png")]
    [HelpURL("Packages/com.twest.ages.music/Documentation~/index.md")]
    [CreateAssetMenu(menuName = "AGES/Music/Pattern", fileName = "Pattern")]
    public sealed class AgesPattern : AgesMusicAsset
    {
        [Serializable]
        public struct Row
        {
            [Range(0, 127)] public int note;
            [Range(1, 127)] public int velocity;
            [Tooltip("Bit s = step s plays.")] public ulong on;
            [Tooltip("Bit s = step s holds the previous note.")] public ulong tie;
            public bool muted;
        }

        [Tooltip("Rows of page 1, then page 2, and so on.")]
        public Row[] rows = Array.Empty<Row>();
        [Range(1, 16)] public int pages = 1;
        [Range(1, 64)] public int stepsPerPage = 16;
        public MusicQuantize step = MusicQuantize.Sixteenth;
        public bool loop = true;
        public bool autoPage = true;
    }
}
