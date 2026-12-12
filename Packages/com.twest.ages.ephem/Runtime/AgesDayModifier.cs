// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Ephem
{
    public enum DayModifierMode { Global, Volume, Time }

    [Serializable]
    public struct DayOverride
    {
        [Tooltip("Name of the day profile channel to override.")]
        public string channel;
        [Tooltip("Value the channel takes while this modifier applies.")]
        public float value;
    }

    /// <summary>
    /// Overrides channels, and optionally holds the time of day, while the viewer
    /// is inside a volume (or always, in Global mode).
    /// </summary>
    [ExecuteAlways]
    [AddComponentMenu("AGES/Ephem/Day Modifier")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.ephem/Editor/Icons/AgesEphemComponent.png")]
    public sealed class AgesDayModifier : MonoBehaviour
    {
        [Tooltip("Empty = every world.")] public AgesEphemWorld world;
        [Tooltip("Global applies everywhere; Volume applies while the viewer is inside this object's volume.")]
        public DayModifierMode mode = DayModifierMode.Volume;
        [Tooltip("When several modifiers apply, the higher priority wins.")]
        public int priority;
        [Min(0), Tooltip("Meters inside the surface over which the weight reaches 1.")] public float blendDistance = 2;
        [Min(0), Tooltip("Seconds; 0 = no ramp.")] public float blendTime;
        [Tooltip("Freeze the time of day at the held hour while this modifier applies.")]
        public bool holdTime;
        [Tooltip("Hour of the day the clock is held at, when hold time is on.")]
        [Min(0)] public float heldHour = 12;
        [Tooltip("Channels to override and the values they take.")]
        public List<DayOverride> overrides = new List<DayOverride>();

        static readonly List<AgesDayModifier> s_All = new List<AgesDayModifier>();
        static uint s_NextId;
        public static IReadOnlyList<AgesDayModifier> All => s_All;

        public uint Id { get; private set; }
        public int Version { get; private set; } = 1;

        void OnEnable()
        {
            if (Id == 0) Id = ++s_NextId;
            Version++;
            s_All.Add(this);
        }

        void OnDisable() => s_All.Remove(this);
        void OnValidate() => Version++;

        /// <summary>Negative inside. Exact for box and sphere colliders.</summary>
        public float SignedDistance(Vector3 point)
        {
            var shape = GetComponent<Collider>();
            if (shape == null) return float.MaxValue;
            if (shape is SphereCollider sphere)
            {
                Vector3 s = sphere.transform.lossyScale;
                float radius = sphere.radius * Mathf.Max(Mathf.Abs(s.x), Mathf.Abs(s.y), Mathf.Abs(s.z));
                return Vector3.Distance(point, sphere.transform.TransformPoint(sphere.center)) - radius;
            }
            if (shape is BoxCollider box)
            {
                Transform t = box.transform;
                Vector3 s = t.lossyScale;
                Vector3 local = t.InverseTransformPoint(point) - box.center;
                var d = new Vector3((Mathf.Abs(local.x) - box.size.x * 0.5f) * Mathf.Abs(s.x),
                                    (Mathf.Abs(local.y) - box.size.y * 0.5f) * Mathf.Abs(s.y),
                                    (Mathf.Abs(local.z) - box.size.z * 0.5f) * Mathf.Abs(s.z));
                float outside = Vector3.Max(d, Vector3.zero).magnitude;
                return outside + Mathf.Min(Mathf.Max(d.x, d.y, d.z), 0);
            }
            // Other shapes: distance outside; inside counts as fully blended.
            float distance = Vector3.Distance(point, shape.ClosestPoint(point));
            return distance > 1e-5f ? distance : -Mathf.Max(blendDistance, 1e-3f);
        }
    }
}
