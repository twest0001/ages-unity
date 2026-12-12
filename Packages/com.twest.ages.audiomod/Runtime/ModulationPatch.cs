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
        [Tooltip("Control bus read by this input.")]
        public ControlBus bus;
        [Tooltip("Sample the bus value once and hold it instead of following it.")]
        public bool sampleAndHold;
        [Tooltip("Curve applied to the bus value before it is used.")]
        public TransformCurve transform = TransformCurve.Linear;
        [Tooltip("Scale factor used by the selected curve.")]
        public float scalar = 2.5f;
        [Tooltip("Curve used when the transform is set to custom.")]
        public AnimationCurve custom = AnimationCurve.Linear(0f, 0f, 1f, 1f);
    }

    /// <summary>Combines several buses into one value of a parameter.</summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Patch", fileName = "Patch")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodAsset.png")]
    public sealed class ModulationPatch : ScriptableObject
    {
        [Tooltip("Parameter that gives the patch result its unit, range, and mixing rule.")]
        public ModulationParameter parameter;
        [Tooltip("Turn the patch off so it has no effect.")]
        public bool bypass;
        [Tooltip("Bus inputs that are combined into the patch value.")]
        public List<PatchInput> inputs = new List<PatchInput>();
    }
}
