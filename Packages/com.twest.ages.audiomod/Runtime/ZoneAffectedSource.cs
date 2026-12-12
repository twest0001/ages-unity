// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.AudioMod
{
    /// <summary>Applies the audio zones to an AudioSource: volume and, with a filter, low-pass.</summary>
    [AddComponentMenu("AGES/Audio Modulation/Zone Affected Source")]
    [RequireComponent(typeof(AudioSource))]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodComponent.png")]
    public sealed class ZoneAffectedSource : MonoBehaviour
    {
        [Tooltip("Empty = the first active world")] public AudioModWorld world;
        [Tooltip("Low-pass filter whose cutoff the audio zones control for this source.")]
        public AudioLowPassFilter lowPass;
        [Tooltip("The source's volume without zones")] [Range(0f, 1f)] public float baseVolume = 1f;

        AudioSource _source;
        AudioModWorld _registered;
        int _epoch;

        internal AgesAmSourceState State;

        void Reset()
        {
            lowPass = GetComponent<AudioLowPassFilter>();
            baseVolume = GetComponent<AudioSource>().volume;
        }

        void OnEnable()
        {
            _source = GetComponent<AudioSource>();
            State = default;
        }

        void Update()
        {
            var w = world != null ? world : AudioModWorld.Active;
            int epoch = w == null ? 0 : w.Epoch;
            if (w == _registered && epoch == _epoch) return;
            if (_registered != null) _registered.RemoveSource(this);
            if (w != null) w.AddSource(this);
            _registered = w;
            _epoch = epoch;
            State = default;
        }

        void OnDisable()
        {
            if (_registered != null) _registered.RemoveSource(this);
            _registered = null;
            if (_source != null) _source.volume = baseVolume;
        }

        /// <summary>For an owner that changes the volume every frame (the Ambience Player).</summary>
        internal void SetVolume(float volume)
        {
            baseVolume = volume;
            _source.volume = volume * ((State.flags & 1u) != 0 ? State.gain : 1f);
        }

        /// <summary>Register and apply the zones now, so a sound that starts this frame is not heard without them.</summary>
        internal void Refresh()
        {
            Update();
            if (_registered != null) _registered.Evaluate(this);
        }

        internal void Apply(in AgesAmSourceState state)
        {
            State = state;
            _source.volume = baseVolume * state.gain;
            if (lowPass != null) lowPass.cutoffFrequency = state.lpf;
        }
    }
}
