// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Audio;

namespace Ages.AudioMod
{
    public enum DestinationTarget { Volume, Pitch, LowPassCutoff, HighPassCutoff, MixerParameter }

    /// <summary>Writes a bus or patch value to an audio property every frame.</summary>
    [AddComponentMenu("AGES/Audio Modulation/Modulation Destination")]
    public sealed class ModulationDestination : MonoBehaviour
    {
        [Tooltip("Empty = the first active world")] public AudioModWorld world;
        [Tooltip("A Control Bus, Patch or Generator")] public ScriptableObject value;
        public DestinationTarget target = DestinationTarget.Volume;
        public AudioSource source;
        public AudioLowPassFilter lowPass;
        public AudioHighPassFilter highPass;
        public AudioMixer mixer;
        public string mixerParameter;
        [Tooltip("Volume and pitch are multiplied by this")] public float baseValue = 1f;

        void Reset()
        {
            source = GetComponent<AudioSource>();
            lowPass = GetComponent<AudioLowPassFilter>();
            highPass = GetComponent<AudioHighPassFilter>();
        }

        void LateUpdate()
        {
            var w = world != null ? world : AudioModWorld.Active;
            if (w == null || !w.TryRead(value, out var v)) return;
            switch (target)
            {
                case DestinationTarget.Volume:
                    if (source != null) source.volume = Mathf.Clamp01(baseValue * v.normalized);
                    break;
                case DestinationTarget.Pitch:
                    if (source != null) source.pitch = baseValue * v.unit;
                    break;
                case DestinationTarget.LowPassCutoff:
                    if (lowPass != null) lowPass.cutoffFrequency = v.unit;
                    break;
                case DestinationTarget.HighPassCutoff:
                    if (highPass != null) highPass.cutoffFrequency = v.unit;
                    break;
                case DestinationTarget.MixerParameter:
                    if (mixer != null) mixer.SetFloat(mixerParameter, v.unit);
                    break;
            }
        }
    }
}
