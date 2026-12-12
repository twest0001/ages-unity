// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.AudioMod
{
    public enum GeneratorKind { Lfo = 0, AdEnvelope = 1, Follower = 2 }
    public enum LfoShape { Sine = 0, UpSaw = 1, DownSaw = 2, Square = 3, Triangle = 4, Exponential = 5, RandomSampleHold = 6 }

    /// <summary>A source that multiplies the buses it is attached to.</summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Generator", fileName = "Generator")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodAsset.png")]
    public sealed class ModulationGenerator : ScriptableObject
    {
        [Tooltip("Type of generator, such as LFO, envelope, or follower.")]
        public GeneratorKind kind = GeneratorKind.Lfo;
        [Tooltip("Turn the generator off so it has no effect.")]
        public bool bypass;
        [Tooltip("Restart the generator when it ends instead of stopping.")]
        public bool loop = true;
        [Tooltip("Follower: output 1 - level")] public bool invert;
        [Header("LFO")]
        [Tooltip("Waveform of the LFO.")]
        public LfoShape shape = LfoShape.Sine;
        [Min(0f)] public float frequency = 1f;
        [Tooltip("Height of the waveform; the output swings this far from its center.")]
        public float amplitude = 1f;
        [Tooltip("Value added to the output; shifts the center of the waveform.")]
        public float offset = 0f;
        [Range(0f, 1f)] public float phase = 0f;
        [Range(0f, 1f)] public float pulseWidth = 0.5f;
        [Tooltip("Shape factor for the exponential waveform; higher bends the curve more.")]
        public float exponentialFactor = 3.5f;
        [Tooltip("Random seed; the same seed gives the same sequence.")]
        public uint seed = 1;
        [Header("Attack / decay envelope")]
        [Min(0f)] public float attackTime = 0.2f;
        [Min(0f)] public float decayTime = 0.2f;
        [Min(0.0001f)] public float attackCurve = 1f;
        [Min(0.0001f)] public float decayCurve = 1f;
        [Header("Follower")]
        [Tooltip("Multiplier applied to the followed level; higher gives a stronger output.")]
        public float gain = 1f;
    }
}
