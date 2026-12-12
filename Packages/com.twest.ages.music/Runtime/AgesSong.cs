// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Music
{
    /// <summary>A song: the bytes of a standard MIDI file, or a bare clock.</summary>
    [Icon("Packages/com.twest.ages.music/Editor/Icons/AgesSong.png")]
    [HelpURL("Packages/com.twest.ages.music/Documentation~/index.md")]
    [CreateAssetMenu(menuName = "AGES/Music/Song", fileName = "Song")]
    public sealed class AgesSong : AgesMusicAsset
    {
        [Tooltip("The MIDI file. Empty = a bare clock at the default tempo.")]
        [SerializeField, HideInInspector] byte[] midi = System.Array.Empty<byte>();
        [Tooltip("Used when the file has no tempo.")]
        [Range(10, 960)] public float defaultBpm = 120;
        [Tooltip("Bars before bar 1 at the start of the file.")]
        [Min(0)] public int countInBars;
        [Tooltip("0 = take the length from the file (a bare clock is endless).")]
        [Min(0)] public int lengthBars;
        public bool loop;

        public byte[] Midi
        {
            get => midi;
            set => midi = value ?? System.Array.Empty<byte>();
        }
    }
}
