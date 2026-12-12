// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.AudioMod
{
    public enum ParameterKind
    {
        Plain = 0, Scaled = 1, Volume = 2, Bipolar = 3, LowPassFrequency = 4, HighPassFrequency = 5, Additive = 6,
    }

    /// <summary>Unit, range and mix rule of a modulated value.</summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Modulation Parameter", fileName = "Parameter")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodAsset.png")]
    public sealed class ModulationParameter : ScriptableObject
    {
        [Tooltip("Kind of value this parameter represents, such as volume or pitch.")]
        public ParameterKind kind = ParameterKind.Volume;
        [Tooltip("Normalised")] public float defaultValue = 1f;
        [Tooltip("dB, Hz or the parameter's own unit")] public float unitMin = -60f;
        [Tooltip("Value in the parameter's unit that a normalized 1 maps to.")]
        public float unitMax = 0f;
        [Tooltip("Clamp the normalized result to 0..1")] public bool clamp = true;
    }
}
