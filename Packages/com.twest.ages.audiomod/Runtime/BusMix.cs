// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AudioMod
{
    [Serializable]
    public sealed class MixStage
    {
        [Tooltip("Control bus that this stage drives toward its target value.")]
        public ControlBus bus;
        [Tooltip("Normalized target")] public float value = 1f;
        [Min(0f)] public float attackTime = 0.1f;
        [Min(0f)] public float releaseTime = 0.1f;
    }

    /// <summary>Targets for several buses, faded in and out together.</summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Bus Mix", fileName = "Mix")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodAsset.png")]
    public sealed class BusMix : ScriptableObject
    {
        [Tooltip("Activating again restarts from the bus defaults")] public bool retrigger;
        [Tooltip("Seconds; negative = until deactivated")] public float duration = -1f;
        [Tooltip("Bus stages that fade in and out together when this mix is active.")]
        public List<MixStage> stages = new List<MixStage>();
    }
}
