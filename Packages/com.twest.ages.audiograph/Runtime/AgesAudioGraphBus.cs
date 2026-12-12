// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Audio;

namespace Ages.Audiograph
{
    /// <summary>
    /// A mixer group with the "AGES Graph Bus" effect: voices sent to it render
    /// inside the effect, many in one library call, without an AudioSource each.
    /// </summary>
    [AddComponentMenu("AGES/Audio Graph/Audio Graph Bus")]
    [Icon("Packages/com.twest.ages.audiograph/Editor/Icons/AudioBus.png")]
    [HelpURL("https://github.com/twest0001/ages-unity/blob/main/docs/systems/audiograph/DESIGN.md")]
    public sealed class AgesAudioGraphBus : MonoBehaviour
    {
        [Tooltip("The \"Bus\" parameter of the AGES Graph Bus effect on the group.")]
        [Range(0, AudioShim.MaxBuses - 1)] public int bus;

        [Tooltip("The mixer group that carries the effect.")]
        public AudioMixerGroup group;

        [Tooltip("Voices this bus accepts; further ones are refused.")]
        [Min(1)] public int maxVoices = 64;

        [Tooltip("Report peak and RMS of every voice on this bus.")]
        public bool meters;

        [Tooltip("Keeps the mixer processing while the bus plays: a silent source on the group.")]
        public bool keepAwake = true;

        readonly HashSet<AgesVoice> _voices = new HashSet<AgesVoice>();
        AudioSource _awake;
        AudioClip _silence;

        public int VoiceCount
        {
            get
            {
                _voices.RemoveWhere(v => !v.IsAlive);
                return _voices.Count;
            }
        }

        internal bool Accepts() => VoiceCount < maxVoices;
        internal void Add(AgesVoice voice) => _voices.Add(voice);

        // Unity does not run a group's effects when nothing plays into it.
        void OnEnable()
        {
            if (!Application.isPlaying || !keepAwake || group == null) return;
            if (_awake == null)
            {
                _silence = AudioClip.Create("AGES bus keep-awake", 1024, 1, AudioSettings.outputSampleRate, false);
                _awake = gameObject.AddComponent<AudioSource>();
                _awake.hideFlags = HideFlags.HideInInspector;
                _awake.clip = _silence;
                _awake.loop = true;
                _awake.spatialBlend = 0f;
                _awake.priority = 0;
                _awake.outputAudioMixerGroup = group;
            }
            _awake.Play();
        }

        void OnDisable()
        {
            if (_awake != null) _awake.Stop();
        }

        void OnDestroy()
        {
            if (_silence != null) Destroy(_silence);
        }
    }
}
