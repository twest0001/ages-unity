// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Wind
{
    /// <summary>A directional (transform forward) or point wind source added to the global wind.</summary>
    [ExecuteAlways, AddComponentMenu("AGES/Wind/Wind Source")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // OnEnable and OnDisable keep it current
    [UnityEngine.Icon("Packages/com.twest.ages.wind/Editor/Icons/AgesWindComponent.png")]
    public class WindSource : MonoBehaviour
    {
        public enum SourceType { Directional, Point }

        internal static readonly List<WindSource> Active = new List<WindSource>();

        [Tooltip("Whether the wind blows in one direction everywhere or outward from a point.")]
        public SourceType type = SourceType.Point;
        [Min(0)] public float strength = 1f;
        [Tooltip("Meters per second.")]
        [Min(0)] public float speed = 5f;
        [Min(0)] public float minGust = 0.1f;
        [Min(0)] public float maxGust = 0.2f;
        [Min(0)] public float radius = 10f;

        void OnEnable() => Active.Add(this);
        void OnDisable() => Active.Remove(this);

        internal AgesWindSourceDesc ToNative()
        {
            return new AgesWindSourceDesc
            {
                size = (uint)System.Runtime.InteropServices.Marshal.SizeOf<AgesWindSourceDesc>(),
                version = AgesWindH.AGES_WIND_STRUCT_VERSION,
                type = type == SourceType.Directional ? AgesWindH.AGES_WIND_SOURCE_DIRECTIONAL : AgesWindH.AGES_WIND_SOURCE_POINT,
                enabled = 1u,
                position = WindMath.ToNative(transform.position),
                direction = WindMath.ToNative(transform.forward),
                strength = strength,
                speed_mps = speed,
                min_gust = minGust,
                max_gust = maxGust,
                radius = radius,
            };
        }

        void OnDrawGizmosSelected()
        {
            Gizmos.color = Color.cyan;
            if (type == SourceType.Point) Gizmos.DrawWireSphere(transform.position, radius);
            else Gizmos.DrawRay(transform.position, transform.forward * 3f);
        }
    }
}
