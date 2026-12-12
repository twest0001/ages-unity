// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Stream
{
    /// <summary>What a source asks of the cells in range.</summary>
    public enum StreamTargetState
    {
        Loaded = 1,
        Activated = 2,
    }

    /// <summary>Lower streams first.</summary>
    public enum StreamSourcePriority
    {
        Highest = 0,
        High = 64,
        Normal = 128,
        Low = 192,
        Lowest = 255,
    }

    /// <summary>A sphere, or a spherical sector around the source's facing.</summary>
    [Serializable]
    public sealed class StreamSourceShape
    {
        [Tooltip("Radius = the grid's loading range x Range Scale.")]
        public bool useGridRange = true;
        [Min(0f), AgesUnit("m")] public float radius = 100f;
        [Min(0f)] public float rangeScale = 1f;
        public bool sector;
        [Range(1f, 360f), AgesUnit("°"), Tooltip("Full cone angle.")] public float sectorAngle = 90f;
        public Vector3 offset;
        public Vector3 rotation;
    }

    /// <summary>
    /// Pulls cells in around its transform. Put it on cameras and player objects;
    /// every enabled source counts.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // statics are reset or kept on purpose
    [ExecuteAlways] // registers in Edit Mode too, for a world driven by Tick
    [AddComponentMenu("AGES/World Streaming/Streaming Source")]
    [Icon("Packages/com.twest.ages.stream/Editor/Icons/StreamingSource.png")]
    public sealed class StreamingSource : MonoBehaviour
    {
        public StreamTargetState targetState = StreamTargetState.Activated;
        public StreamSourcePriority priority = StreamSourcePriority.Normal;
        [Tooltip("Cells this source needs critically may block loading.")]
        public bool blockOnSlow;
        [Tooltip("Load what is ahead of the movement first.")]
        public bool velocitySorting;
        [Tooltip("Ignore height even on 3D grids.")]
        public bool ignoreHeight;
        [Tooltip("Grid names this source streams. Empty = all.")]
        public List<string> includeGrids = new List<string>();
        [Tooltip("Grid names this source skips.")]
        public List<string> excludeGrids = new List<string>();
        [Tooltip("Empty = one sphere of each grid's loading range.")]
        public List<StreamSourceShape> shapes = new List<StreamSourceShape>();
        [Min(0f), AgesUnit("m"), Tooltip("Added to every radius (prediction margin).")]
        public float extraRadius;

        static readonly List<StreamingSource> s_All = new List<StreamingSource>();
        /// <summary>The enabled sources, in the order they were enabled.</summary>
        public static IReadOnlyList<StreamingSource> All => s_All;

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void Clear() => s_All.Clear();

        void OnEnable()
        {
            if (!s_All.Contains(this)) s_All.Add(this);
        }

        void OnDisable() => s_All.Remove(this);

        /// <summary>Stable while the object lives; keys the library's velocity history.</summary>
        public ulong Id => EntityId.ToULong(GetEntityId());

        void OnDrawGizmosSelected()
        {
            Gizmos.color = targetState == StreamTargetState.Activated ? new Color(0.3f, 0.9f, 0.4f) : new Color(0.3f, 0.6f, 1f);
            foreach (var s in shapes)
            {
                if (s.useGridRange) continue; // depends on the layout; the cell view draws those
                var rotation = transform.rotation * Quaternion.Euler(s.rotation);
                var centre = transform.position + transform.rotation * s.offset;
                float radius = s.radius + extraRadius;
                if (!s.sector || s.sectorAngle >= 360f)
                {
                    Gizmos.DrawWireSphere(centre, radius);
                    continue;
                }
                float half = s.sectorAngle * 0.5f;
                var previous = Vector3.zero;
                for (int i = 0; i <= 24; i++)
                {
                    var point = centre + rotation * (Quaternion.Euler(0f, Mathf.Lerp(-half, half, i / 24f), 0f) * Vector3.forward * radius);
                    if (i == 0 || i == 24) Gizmos.DrawLine(centre, point);
                    if (i > 0) Gizmos.DrawLine(previous, point);
                    previous = point;
                }
            }
        }
    }
}
