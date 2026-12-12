// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AudioMod
{
    /// <summary>
    /// Everything a world plays with. Buses used by mixes and patches, and the
    /// parameters, generators and layers they use, are collected when cooked.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Modulation Bank", fileName = "Bank")]
    public sealed class ModulationBank : ScriptableObject
    {
        public List<ControlBus> buses = new List<ControlBus>();
        public List<ModulationGenerator> generators = new List<ModulationGenerator>();
        public List<ModulationPatch> patches = new List<ModulationPatch>();
        public List<BusMix> mixes = new List<BusMix>();
        public List<AmbiencePalette> palettes = new List<AmbiencePalette>();

        /// <summary>The library id of an asset: the name id of its name.</summary>
        public static uint IdOf(Object asset) => asset == null ? 0u : AgesCore.NameId(asset.name);
    }
}
