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
            [Tooltip("MIDI note, 0 to 127, this row plays.")]
            [Range(0, 127)] public int note;
            [Tooltip("Note velocity, 1 to 127; higher is louder.")]
            [Range(1, 127)] public int velocity;
            [Tooltip("Bit s = step s plays.")] public ulong on;
            [Tooltip("Bit s = step s holds the previous note.")] public ulong tie;
            [Tooltip("Silence this row without removing it.")]
            public bool muted;
        }

        [Tooltip("Rows of page 1, then page 2, and so on.")]
        public Row[] rows = Array.Empty<Row>();
        [Tooltip("Number of pages of steps in the pattern, 1 to 16.")]
        [Range(1, 16)] public int pages = 1;
        [Tooltip("Number of steps on each page, 1 to 64.")]
        [Range(1, 64)] public int stepsPerPage = 16;
        [Tooltip("Length of one step, such as a sixteenth note.")]
        public MusicQuantize step = MusicQuantize.Sixteenth;
        [Tooltip("Repeat the pattern when it ends.")]
        public bool loop = true;
        [Tooltip("Move to the next page automatically while playing.")]
        public bool autoPage = true;
    }
}
