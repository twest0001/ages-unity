// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Envq
{
    /// <summary>Makes noises at this object, from the editor's events or code.</summary>
    [AddComponentMenu("AGES/Environment Queries/Noise Emitter")]
    [Icon("Packages/com.twest.ages.envq/Editor/Icons/Perception.png")]
    public sealed class AgesNoiseEmitter : MonoBehaviour
    {
        [Tooltip("How loud the noise is; listeners hear it only if it is loud enough for their range.")]
        [Min(0)] public float loudness = 1f;
        [Tooltip("0 = as far as listeners hear.")] [Min(0)] public float maxRange;
        [Tooltip("Label that perception and queries can use to tell kinds of noise apart.")]
        public string noiseTag;
        [Tooltip("Who made it. Empty: this object's Query Entity.")] public AgesQueryEntity instigator;

        void OnDrawGizmosSelected()
        {
            if (maxRange <= 0f) return; // 0 = as far as listeners hear: no fixed range to show
            var c = transform.position;
            Gizmos.color = new Color(0.3f, 0.9f, 0.5f, 0.08f);
            Gizmos.DrawSphere(c, maxRange);
            Gizmos.color = new Color(0.3f, 0.9f, 0.5f, 0.9f);
            Gizmos.DrawWireSphere(c, maxRange);
        }

        public void MakeNoise() => AgesPerceptionEvents.ReportNoise(transform.position,
            instigator != null ? instigator : GetComponentInParent<AgesQueryEntity>(), loudness, maxRange, noiseTag);
    }
}
