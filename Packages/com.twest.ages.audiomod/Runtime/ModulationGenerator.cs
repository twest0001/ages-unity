// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.AudioMod
{
    public enum GeneratorKind { Lfo = 0, AdEnvelope = 1, Follower = 2 }
    public enum LfoShape { Sine = 0, UpSaw = 1, DownSaw = 2, Square = 3, Triangle = 4, Exponential = 5, RandomSampleHold = 6 }

    /// <summary>A source that multiplies the buses it is attached to.</summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Generator", fileName = "Generator")]
    public sealed class ModulationGenerator : ScriptableObject
    {
        public GeneratorKind kind = GeneratorKind.Lfo;
        public bool bypass;
        public bool loop = true;
        [Tooltip("Follower: output 1 - level")] public bool invert;
        [Header("LFO")]
        public LfoShape shape = LfoShape.Sine;
        [Min(0f)] public float frequency = 1f;
        public float amplitude = 1f;
        public float offset = 0f;
        [Range(0f, 1f)] public float phase = 0f;
        [Range(0f, 1f)] public float pulseWidth = 0.5f;
        public float exponentialFactor = 3.5f;
        public uint seed = 1;
        [Header("Attack / decay envelope")]
        [Min(0f)] public float attackTime = 0.2f;
        [Min(0f)] public float decayTime = 0.2f;
        [Min(0.0001f)] public float attackCurve = 1f;
        [Min(0.0001f)] public float decayCurve = 1f;
        [Header("Follower")]
        public float gain = 1f;
    }
}
