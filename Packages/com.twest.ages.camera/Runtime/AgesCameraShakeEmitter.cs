// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Cameras
{
    /// <summary>A shake emitted from this position, weaker for views further away.</summary>
    [AddComponentMenu("AGES/Camera/Camera Shake Emitter")]
    public sealed class AgesCameraShakeEmitter : MonoBehaviour
    {
        public AgesCameraSet set;
        public string shake = "Shake";
        [Tooltip("metres, full strength inside")] public float innerRadius = 2f;
        [Tooltip("metres, nothing outside")] public float outerRadius = 20f;
        public bool quadraticFalloff = true;
        public float scale = 1f;

        internal AgesCameraSource Source;

        void OnEnable() => AgesCameraWorld.Add(this);
        void OnDisable() => AgesCameraWorld.Remove(this);

        void OnDrawGizmosSelected()
        {
            Gizmos.color = Color.yellow;
            Gizmos.DrawWireSphere(transform.position, innerRadius);
            Gizmos.color = Color.gray;
            Gizmos.DrawWireSphere(transform.position, outerRadius);
        }
    }
}
