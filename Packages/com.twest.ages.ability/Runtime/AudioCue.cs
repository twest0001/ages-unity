// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>Plays a clip once for a one-off cue, or loops while a lasting cue is active.</summary>
    [RequireComponent(typeof(AudioSource))]
    [AddComponentMenu("AGES/Abilities/Cues/Audio Cue")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/Cue.png")]
    public sealed class AudioCue : CueHandler
    {
        public AudioClip clip;
        [Range(0, 1)] public float volume = 1;
        public bool loopWhileActive = true;

        AudioSource _source;
        AudioSource Source => _source != null ? _source : (_source = GetComponent<AudioSource>());

        void Play(bool loop)
        {
            if (clip == null) return;
            Source.clip = clip;
            Source.volume = volume;
            Source.loop = loop;
            Source.Play();
        }

        public override void OnExecuted(in CueParameters cue) => Play(false);
        public override void OnActive(in CueParameters cue) => Play(loopWhileActive);
        public override void OnRemoved(in CueParameters cue) => Source.Stop();
    }
}
