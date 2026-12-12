// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Envq
{
    /// <summary>Makes noises at this object, from the editor's events or code.</summary>
    [AddComponentMenu("AGES/Environment Queries/Noise Emitter")]
    [Icon("Packages/com.twest.ages.envq/Editor/Icons/Perception.png")]
    public sealed class AgesNoiseEmitter : MonoBehaviour
    {
        [Min(0)] public float loudness = 1f;
        [Tooltip("0 = as far as listeners hear.")] [Min(0)] public float maxRange;
        public string noiseTag;
        [Tooltip("Who made it. Empty: this object's Query Entity.")] public AgesQueryEntity instigator;

        public void MakeNoise() => AgesPerceptionEvents.ReportNoise(transform.position,
            instigator != null ? instigator : GetComponentInParent<AgesQueryEntity>(), loudness, maxRange, noiseTag);
    }
}
