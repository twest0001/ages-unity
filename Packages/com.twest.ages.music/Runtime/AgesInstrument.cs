// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Music
{
    /// <summary>A sample-playing instrument: key and velocity zones with one envelope.</summary>
    [Icon("Packages/com.twest.ages.music/Editor/Icons/AgesInstrument.png")]
    [HelpURL("Packages/com.twest.ages.music/Documentation~/index.md")]
    [CreateAssetMenu(menuName = "AGES/Music/Instrument", fileName = "Instrument")]
    public sealed class AgesInstrument : AgesMusicAsset
    {
        [Serializable]
        public struct Zone
        {
            public AudioClip clip;
            [Range(0, 127)] public int rootNote;
            [Range(0, 127)] public int minNote, maxNote;
            [Range(1, 127)] public int minVelocity, maxVelocity;
            [Range(-96, 24)] public float gainDb;
            [Range(-1, 1)] public float pan;
            public bool loop;
        }

        public Zone[] zones = Array.Empty<Zone>();
        [Range(-96, 24)] public float volumeDb;
        [Min(0)] public float attack = 0.005f;
        [Min(0)] public float decay = 0.1f;
        [Range(0, 1)] public float sustain = 1;
        [Min(0)] public float release = 0.1f;
    }
}
