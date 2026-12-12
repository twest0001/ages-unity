// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Events;

namespace Ages.Music
{
    /// <summary>Fires on every beat, or on a subdivision of it, as it is heard.</summary>
    [Icon("Packages/com.twest.ages.music/Editor/Icons/AgesMusicBeatSync.png")]
    [HelpURL("Packages/com.twest.ages.music/Documentation~/index.md")]
    [DefaultExecutionOrder(-180)]
    [AddComponentMenu("AGES/Music/Music Beat Sync")]
    public sealed class AgesMusicBeatSync : MonoBehaviour
    {
        [Tooltip("Music clock that provides the beat.")]
        public AgesMusicClock clock;
        [Tooltip("Number of steps each beat is divided into, 1 to 8.")]
        [Range(1, 8)] public int stepsPerBeat = 1;
        /// <summary>The step within the bar, 0 = the downbeat.</summary>
        [Tooltip("The step within the bar, 0 = the downbeat.")]
        public UnityEvent<int> onStep = new UnityEvent<int>();

        int _bar, _step = -1;

        /// <summary>The step last fired, -1 while the clock is stopped.</summary>
        public int CurrentStep => _step;

        void Reset() => clock = GetComponent<AgesMusicClock>();

        void Update()
        {
            if (clock == null || !clock.Playing)
            {
                _step = -1;
                return;
            }
            int step = Mathf.FloorToInt((clock.Beat - 1) * stepsPerBeat);
            if (step == _step && clock.Bar == _bar) return;
            _step = step;
            _bar = clock.Bar;
            onStep.Invoke(step);
        }
    }
}
