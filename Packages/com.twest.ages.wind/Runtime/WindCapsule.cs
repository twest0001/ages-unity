// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Wind
{
    /// <summary>Pushes branches aside: a character, a vehicle. Runs along the transform's up axis.</summary>
    [ExecuteAlways, AddComponentMenu("AGES/Wind/Wind Capsule")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // OnEnable and OnDisable keep it current
    [UnityEngine.Icon("Packages/com.twest.ages.wind/Editor/Icons/AgesWindComponent.png")]
    public class WindCapsule : MonoBehaviour
    {
        internal static readonly List<WindCapsule> Active = new List<WindCapsule>();

        [Min(0)] public float radius = 0.5f;
        [Min(0)] public float height = 1.8f;
        [Min(0)] public float strength = 1000f;
        [Min(0)] public float penetrationFalloff = 1f;

        void OnEnable() => Active.Add(this);
        void OnDisable() => Active.Remove(this);

        Vector3 End(float side) => transform.position + transform.up * (side * Mathf.Max(height * 0.5f - radius, 0f));

        internal unsafe AgesWindCapsuleDesc ToNative()
        {
            return new AgesWindCapsuleDesc
            {
                size = (uint)sizeof(AgesWindCapsuleDesc),
                version = AgesWindH.AGES_WIND_STRUCT_VERSION,
                a = WindMath.ToNative(End(-1f)),
                b = WindMath.ToNative(End(1f)),
                radius = radius,
                strength = strength,
                penetration_falloff = penetrationFalloff,
                enabled = 1u,
            };
        }

        void OnDrawGizmosSelected()
        {
            Gizmos.color = Color.green;
            Gizmos.DrawWireSphere(End(-1f), radius);
            Gizmos.DrawWireSphere(End(1f), radius);
            Gizmos.DrawLine(End(-1f), End(1f));
        }
    }
}
