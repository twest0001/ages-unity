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
            [Tooltip("Sample played for this zone.")]
            public AudioClip clip;
            [Tooltip("MIDI note, 0 to 127, at which the sample plays at its original pitch.")]
            [Range(0, 127)] public int rootNote;
            [Tooltip("Lowest and highest MIDI notes, 0 to 127, that use this zone.")]
            [Range(0, 127)] public int minNote, maxNote;
            [Tooltip("Lowest and highest note velocities, 1 to 127, that use this zone.")]
            [Range(1, 127)] public int minVelocity, maxVelocity;
            [Tooltip("Volume of this zone in decibels; 0 is unchanged and negative is quieter.")]
            [Range(-96, 24)] public float gainDb;
            [Tooltip("Stereo position, -1 left to 1 right; 0 is center.")]
            [Range(-1, 1)] public float pan;
            [Tooltip("Repeat the sample while the note is held.")]
            public bool loop;
        }

        [Tooltip("Sample zones that map note and velocity ranges to clips.")]
        public Zone[] zones = Array.Empty<Zone>();
        [Tooltip("Overall volume of the instrument in decibels; 0 is unchanged and negative is quieter.")]
        [Range(-96, 24)] public float volumeDb;
        [Tooltip("Seconds for the volume to rise to full after a note starts; higher is a softer attack.")]
        [Min(0)] public float attack = 0.005f;
        [Tooltip("Seconds for the volume to fall to the sustain level after the attack.")]
        [Min(0)] public float decay = 0.1f;
        [Tooltip("Volume level, 0 to 1, held while the note is down.")]
        [Range(0, 1)] public float sustain = 1;
        [Tooltip("Seconds for the volume to fade out after the note ends.")]
        [Min(0)] public float release = 0.1f;
    }
}
