// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AudioMod
{
    /// <summary>A named value that mixes and generators drive.</summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Control Bus", fileName = "Bus")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodAsset.png")]
    public sealed class ControlBus : ScriptableObject
    {
        [Tooltip("Parameter that gives this bus its unit, range, and mixing rule.")]
        public ModulationParameter parameter;
        [Tooltip("Normalised")] public float defaultValue = 1f;
        [Tooltip("Turn the bus off so it has no effect.")]
        public bool bypass;
        [Tooltip("Generators whose outputs are multiplied into this bus.")]
        public List<ModulationGenerator> generators = new List<ModulationGenerator>();
    }
}
