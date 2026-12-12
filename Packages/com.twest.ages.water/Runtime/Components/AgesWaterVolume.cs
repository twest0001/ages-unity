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
        [Tooltip("Position of the point in the object's space, in meters.")]
        public Vector3 position;
        [Tooltip("Spline tangents arriving at and leaving the point.")]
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
        [Tooltip("Control points of the water body's spline.")]
        public List<WaterPoint> points = new List<WaterPoint>();
        [Tooltip("Compute spline tangents automatically from the points.")]
        public bool autoTangents = true;
        [Tooltip("Land outlines inside the body that are not water.")]
        public List<WaterIsland> islands = new List<WaterIsland>();
        [Tooltip("Higher wins where bodies overlap.")] public int priority;
        [Tooltip("Height map that gives the ground height for depth, if any.")]
        public AgesWaterHeightmap heightmap;
        [Tooltip("Height in meters added to the water surface.")]
        public float heightOffset;
        [Min(0f)] public float fixedDepth = 5.12f;
        [Min(0.01f)] public float waveFadeDepth = 20.48f;
        [Tooltip("Depth in meters used where no depth data exists, as for an ocean.")]
        public float oceanFallbackDepth = 30f;
        [Tooltip("How this body looks: a Water Material Profile. Empty uses the Water Surface's profile, or the defaults. Each body can have its own.")]
        public ScriptableObject materialProfile;
        [Tooltip("Changes to the profile for this body only.")]
        public AgesWaterLookOverrides lookOverrides = AgesWaterLookOverrides.None;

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
