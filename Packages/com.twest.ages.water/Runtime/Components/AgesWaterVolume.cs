// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Water
{
    /// <summary>A control point of a water body's spline, in the object's space.</summary>
    [Serializable]
    public struct WaterPoint
    {
        public Vector3 position;
        public Vector3 arriveTangent, leaveTangent;
        [Min(0f), Tooltip("Rivers: full width here, m.")] public float width;
        [Min(0f), Tooltip("Depth here, m.")] public float depth;
        [Tooltip("Flow speed along the spline, m/s.")] public float velocity;
    }

    [Serializable]
    public struct WaterIsland
    {
        [Tooltip("Outline of land inside the body, object space.")] public Vector3[] points;
    }

    /// <summary>The shared part of oceans, lakes and rivers.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // kept by OnEnable/OnDisable
    public abstract class AgesWaterVolume : MonoBehaviour
    {
        public List<WaterPoint> points = new List<WaterPoint>();
        public bool autoTangents = true;
        public List<WaterIsland> islands = new List<WaterIsland>();
        [Tooltip("Higher wins where bodies overlap.")] public int priority;
        public AgesWaterHeightmap heightmap;
        public float heightOffset;
        [Min(0f)] public float fixedDepth = 5.12f;
        [Min(0.01f)] public float waveFadeDepth = 20.48f;
        public float oceanFallbackDepth = 30f;
        [Tooltip("Shading, read by the surface renderer.")] public ScriptableObject materialProfile;

        internal static readonly List<AgesWaterVolume> Active = new List<AgesWaterVolume>();
        internal bool Dirty = true;
        internal AgesWaterBody Body;
        internal Matrix4x4 SentTransform;
        internal int SentWaves, SentHeightmap;

        /// <summary>AGES_WATER_BODY_*.</summary>
        public abstract int BodyType { get; }
        public virtual AgesWaterWavesAsset Waves => null;
        public abstract int MinPoints { get; }

        /// <summary>The id in the native world; 0 when not registered.</summary>
        public ulong NativeId => Body.id;

        public void MarkDirty() => Dirty = true;

        protected virtual void OnEnable()
        {
            Active.Add(this);
            Dirty = true;
        }

        protected virtual void OnDisable() => Active.Remove(this); // the manager destroys the native body
        protected virtual void OnValidate() => Dirty = true;

        void Reset() => ResetShape();

        /// <summary>The default outline for a new body.</summary>
        public abstract void ResetShape();

        protected void Square(float half, float depth)
        {
            points.Clear();
            foreach (var p in new[] { new Vector3(-half, 0, -half), new Vector3(-half, 0, half), new Vector3(half, 0, half), new Vector3(half, 0, -half) })
                points.Add(new WaterPoint { position = p, depth = depth, width = 0f });
        }
    }
}
