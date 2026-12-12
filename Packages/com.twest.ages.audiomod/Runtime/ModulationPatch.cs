// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AudioMod
{
    public enum TransformCurve
    {
        Linear = 0, LinearInverse = 1, Exp = 2, ExpInverse = 3, Log = 4, Sine = 5, SineFull = 6, SCurve = 7, Custom = 8,
    }

    [Serializable]
    public sealed class PatchInput
    {
        public ControlBus bus;
        public bool sampleAndHold;
        public TransformCurve transform = TransformCurve.Linear;
        public float scalar = 2.5f;
        public AnimationCurve custom = AnimationCurve.Linear(0f, 0f, 1f, 1f);
    }

    /// <summary>Combines several buses into one value of a parameter.</summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Patch", fileName = "Patch")]
    public sealed class ModulationPatch : ScriptableObject
    {
        public ModulationParameter parameter;
        public bool bypass;
        public List<PatchInput> inputs = new List<PatchInput>();
    }
}
