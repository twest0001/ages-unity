// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Music
{
    /// <summary>
    /// The musical position of a player as it is heard now: the library's position
    /// describes audio not yet played, so the output latency is taken off.
    /// </summary>
    [Icon("Packages/com.twest.ages.music/Editor/Icons/AgesMusicClock.png")]
    [HelpURL("Packages/com.twest.ages.music/Documentation~/index.md")]
    [DefaultExecutionOrder(-190)]
    [AddComponentMenu("AGES/Music/Music Clock")]
    public sealed class AgesMusicClock : MonoBehaviour
    {
        [Tooltip("Music player whose position this clock reports.")]
        public AgesMusicPlayer player;
        [Tooltip("Added to the audio buffer latency, in milliseconds.")]
        public float latencyOffsetMs;

        public int Bar { get; private set; } = 1;
        /// <summary>1 = the downbeat; the fraction is how far into the beat.</summary>
        public float Beat { get; private set; } = 1;
        public float BeatPhase => Beat - Mathf.Floor(Beat);
        public float Bpm { get; private set; }
        public bool Playing { get; private set; }

        void Reset() => player = GetComponent<AgesMusicPlayer>();

        void Update()
        {
            if (player == null || !player.TryGetState(out var state)) return;
            AudioSettings.GetDSPBufferSize(out int length, out int buffers);
            float latency = (float)length * buffers / AudioSettings.outputSampleRate + latencyOffsetMs / 1000f;
            Playing = state.transport == AgesMusicH.AGES_MUS_TRANSPORT_PLAYING;
            Bpm = state.bpm * state.speed;
            // A signature beat is 4 / denominator quarter notes.
            float perSecond = Playing ? Bpm / 60f * state.denominator / 4f : 0;
            float beats = state.beat - 1 - latency * perSecond;
            int bar = state.bar;
            while (beats < 0 && state.numerator > 0)
            {
                beats += state.numerator;
                bar--;
            }
            Bar = bar;
            Beat = beats + 1;
        }

        /// <summary>Seconds until the next beat is heard.</summary>
        public float SecondsToNextBeat => Bpm > 0 ? (1 - BeatPhase) * 60f / Bpm : 0;
    }
}
