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
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodAsset.png")]
    public sealed class ModulationBank : ScriptableObject
    {
        [Tooltip("Control buses that this bank contains.")]
        public List<ControlBus> buses = new List<ControlBus>();
        [Tooltip("Generators that this bank contains.")]
        public List<ModulationGenerator> generators = new List<ModulationGenerator>();
        [Tooltip("Patches that this bank contains.")]
        public List<ModulationPatch> patches = new List<ModulationPatch>();
        [Tooltip("Bus mixes that this bank contains.")]
        public List<BusMix> mixes = new List<BusMix>();
        [Tooltip("Ambience palettes that this bank contains.")]
        public List<AmbiencePalette> palettes = new List<AmbiencePalette>();

        /// <summary>The library id of an asset: the name id of its name.</summary>
        public static uint IdOf(Object asset) => asset == null ? 0u : AgesCore.NameId(asset.name);
    }
}
