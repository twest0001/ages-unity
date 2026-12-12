// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Cloth
{
    public enum ClothWindShape { Global, Box }

    /// <summary>Wind for cloth: blows along the transform's forward axis, everywhere or inside a box.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // OnEnable and OnDisable keep the list
    [ExecuteAlways]
    [AddComponentMenu("AGES/Cloth/Cloth Wind")]
    [Icon("Packages/com.twest.ages.cloth/Editor/Icons/AgesClothWind.png")]
    [HelpURL("Packages/com.twest.ages.cloth/Documentation~/index.md")]
    public sealed class AgesClothWind : MonoBehaviour
    {
        [Tooltip("Whether the wind blows everywhere or only inside a box.")]
        public ClothWindShape shape = ClothWindShape.Global;
        [Tooltip("Wind speed in meters per second; higher pushes the cloth harder.")]
        [Min(0), AgesUnit("m/s")] public float speed = 5f;
        [Range(0, 1), Tooltip("How much the speed and direction vary over time.")]
        public float gustStrength = 0.5f;
        [Tooltip("How often the gusts vary, in Hz; higher gives faster flutter.")]
        [Min(0), AgesUnit("Hz")] public float gustFrequency = 0.4f;
        [AgesUnit("m"), Tooltip("Box wind: size of the zone, in the transform's frame.")]
        public Vector3 size = new Vector3(5, 3, 5);

        static readonly List<AgesClothWind> s_Active = new List<AgesClothWind>();

        void OnEnable()
        {
            if (!s_Active.Contains(this)) s_Active.Add(this);
        }

        void OnDisable() => s_Active.Remove(this);

        /// <summary>This wind's velocity at a time (m/s, world). Deterministic in time.</summary>
        public Vector3 VelocityAt(float time)
        {
            float t = time * gustFrequency;
            float gust = (Mathf.PerlinNoise(t, 0.37f) - 0.5f) * 2f;
            float swayX = (Mathf.PerlinNoise(t * 1.7f, 11.1f) - 0.5f) * 2f;
            float swayY = (Mathf.PerlinNoise(t * 1.3f, 23.7f) - 0.5f) * 2f;
            var dir = transform.forward + (transform.right * swayX + transform.up * swayY * 0.4f) * (gustStrength * 0.6f);
            return dir.normalized * (speed * Mathf.Max(0, 1 + gust * gustStrength));
        }

        public bool Contains(Vector3 world)
        {
            if (shape == ClothWindShape.Global) return true;
            var local = transform.InverseTransformPoint(world);
            return Mathf.Abs(local.x) <= size.x * 0.5f && Mathf.Abs(local.y) <= size.y * 0.5f && Mathf.Abs(local.z) <= size.z * 0.5f;
        }

        /// <summary>Sum of every enabled wind at a point.</summary>
        public static Vector3 Sample(Vector3 world, float time)
        {
            var total = Vector3.zero;
            for (int i = 0; i < s_Active.Count; i++)
                if (s_Active[i].Contains(world))
                    total += s_Active[i].VelocityAt(time);
            return total;
        }

        void OnDrawGizmos()
        {
            Gizmos.color = new Color(0.5f, 0.9f, 1f, 0.7f);
            var from = transform.position;
            var to = from + transform.forward * Mathf.Clamp(speed * 0.2f, 0.3f, 3f);
            Gizmos.DrawLine(from, to);
            Gizmos.DrawLine(to, to - transform.forward * 0.2f + transform.right * 0.1f);
            Gizmos.DrawLine(to, to - transform.forward * 0.2f - transform.right * 0.1f);
            if (shape != ClothWindShape.Box) return;
            Gizmos.matrix = transform.localToWorldMatrix;
            Gizmos.DrawWireCube(Vector3.zero, size);
        }
    }
}
