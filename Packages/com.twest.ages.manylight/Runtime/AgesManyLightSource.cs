// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One light of the many-lights system. Deliberately not a Unity Light, so URP
// never lights the same source a second time.
using System.Collections.Generic;
using UnityEngine;

namespace Ages.ManyLight
{
    public enum AgesManyLightType { Point = 0, Spot = 1, Rect = 2 }

    [ExecuteAlways]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [AddComponentMenu("AGES/Many Lights/Light Source")]
    [UnityEngine.Icon("Packages/com.twest.ages.manylight/Editor/Icons/AgesManylightComponent.png")]
    public sealed class AgesManyLightSource : MonoBehaviour
    {
        [Tooltip("Kind of light: point, spot, or rectangle.")]
        public AgesManyLightType type = AgesManyLightType.Point;
        [ColorUsage(false)] public Color color = Color.white;
        [Min(0f), Tooltip("Candela")] public float intensity = 10f;
        [Min(0.01f)] public float range = 10f;
        [Range(0f, 89f), Tooltip("Half angle, degrees")] public float innerAngle = 20f;
        [Range(1f, 89f), Tooltip("Half angle, degrees")] public float outerAngle = 30f;
        [Min(0f)] public float sourceRadius = 0.05f;
        [Min(0f)] public float sourceLength;
        [Tooltip("Width (x) and height (y) of the rectangle light in meters.")]
        public Vector2 rectSize = new Vector2(1f, 1f);
        [Tooltip("Whether this light casts shadows.")]
        public bool castShadows = true;

        public static readonly List<AgesManyLightSource> All = new List<AgesManyLightSource>();

        void OnEnable() => All.Add(this);
        void OnDisable() => All.Remove(this);

        void OnDrawGizmosSelected()
        {
            Gizmos.color = color;
            Gizmos.DrawWireSphere(transform.position, range);
        }
    }
}
