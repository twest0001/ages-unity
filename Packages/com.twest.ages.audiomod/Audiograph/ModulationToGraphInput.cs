// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Audiograph;
using UnityEngine;

namespace Ages.AudioMod
{
    /// <summary>
    /// Writes modulation values into the float inputs of an Audio Graph Source
    /// each frame. Neither library knows about the other.
    /// </summary>
    [AddComponentMenu("AGES/Audio Modulation/Modulation To Graph Input")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodComponent.png")]
    public sealed class ModulationToGraphInput : MonoBehaviour
    {
        [Serializable]
        public sealed class Binding
        {
            [Tooltip("A Control Bus, Patch or Generator")] public ScriptableObject value;
            [Tooltip("Name of a float input of the graph")] public string input;
            [Tooltip("Send dB, Hz or the parameter's unit instead of the normalized value")] public bool unit;
        }

        [Tooltip("Empty = the first active world")] public AudioModWorld world;
        [Tooltip("Audio Graph Source whose float inputs receive the modulation values.")]
        public AgesAudioGraphSource source;
        [Tooltip("Pairs of modulation source and graph input name that are written every frame.")]
        public Binding[] bindings = Array.Empty<Binding>();

        void Reset() => source = GetComponent<AgesAudioGraphSource>();

        // After every world's Update, so the values are this frame's.
        void LateUpdate()
        {
            var w = world != null ? world : AudioModWorld.Active;
            if (w == null || source == null) return;
            foreach (var binding in bindings)
                if (w.TryRead(binding.value, out var v))
                    source.SetFloat(binding.input, binding.unit ? v.unit : v.normalized);
        }
    }
}
