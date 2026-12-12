// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>Plays the particle systems under the prefab; stops them when the cue is removed.</summary>
    [AddComponentMenu("AGES/Abilities/Cues/Particle Cue")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/Cue.png")]
    public sealed class ParticleCue : CueHandler
    {
        ParticleSystem[] _systems;

        ParticleSystem[] Systems => _systems ?? (_systems = GetComponentsInChildren<ParticleSystem>(true));

        void Play()
        {
            foreach (var s in Systems)
            {
                s.Clear(false);
                s.Play(false);
            }
        }

        public override void OnExecuted(in CueParameters cue) => Play();
        public override void OnActive(in CueParameters cue) => Play();

        public override void WhileActive(in CueParameters cue)
        {
            if (Systems.Length > 0 && !Systems[0].isPlaying) Play();
        }

        public override void OnRemoved(in CueParameters cue)
        {
            foreach (var s in Systems) s.Stop(false, ParticleSystemStopBehavior.StopEmitting);
        }
    }
}
