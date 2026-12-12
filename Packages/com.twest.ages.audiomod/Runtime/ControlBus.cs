// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AudioMod
{
    /// <summary>A named value that mixes and generators drive.</summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Control Bus", fileName = "Bus")]
    public sealed class ControlBus : ScriptableObject
    {
        public ModulationParameter parameter;
        [Tooltip("Normalised")] public float defaultValue = 1f;
        public bool bypass;
        public List<ModulationGenerator> generators = new List<ModulationGenerator>();
    }
}
