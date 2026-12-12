// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Cameras
{
    /// <summary>A shake emitted from this position, weaker for views further away.</summary>
    [AddComponentMenu("AGES/Camera/Camera Shake Emitter")]
    [UnityEngine.Icon("Packages/com.twest.ages.camera/Editor/Icons/AgesCameraComponent.png")]
    public sealed class AgesCameraShakeEmitter : MonoBehaviour
    {
        [Tooltip("Camera set that holds the shake to play.")]
        public AgesCameraSet set;
        [Tooltip("Name of the shake to play from the set.")]
        public string shake = "Shake";
        [Tooltip("meters, full strength inside")] public float innerRadius = 2f;
        [Tooltip("meters, nothing outside")] public float outerRadius = 20f;
        [Tooltip("Fade strength with the square of distance between the inner and outer radius instead of linearly.")]
        public bool quadraticFalloff = true;
        [Tooltip("Multiplier on the shake strength; 1 is unchanged, 0 is silent.")]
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
