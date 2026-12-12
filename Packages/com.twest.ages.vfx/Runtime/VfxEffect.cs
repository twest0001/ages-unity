// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Vfx
{
    public enum VfxSimTarget { Cpu = 0, Gpu = 1 }
    public enum VfxRenderer { Sprite = 0, Mesh = 1 }
    public enum VfxFacing { Camera = 0, Velocity = 1, Axis = 2 }
    public enum VfxShapeType { Point = 0, Sphere = 1, Box = 2, Cylinder = 3, Ring = 4 }

    [Serializable]
    public class VfxBurst
    {
        [Min(0)] public float time;
        [Min(0)] public int countMin = 20;
        [Min(0)] public int countMax = 20;
        [Tooltip("Fire only in the first N loops; 0 = every loop.")]
        [Min(0)] public int loopLimit;
        [Range(0, 1)] public float probability = 1f;
    }

    [Serializable]
    public class VfxShape
    {
        public VfxShapeType type = VfxShapeType.Point;
        public bool surfaceOnly;
        [Tooltip("Sphere: x radius. Box: half extents. Cylinder: x radius, y half height. Ring: x outer, y inner radius.")]
        public Vector3 size = new Vector3(0.5f, 0.5f, 0.5f);
        public Vector3 offset;
        public Vector3 axis = Vector3.up;
    }

    /// <summary>One emitter. Positions and directions are local to the instance, except gravity.</summary>
    [Serializable]
    public class VfxEmitter
    {
        public string name = "Emitter";
        public bool enabled = true;

        [Header("Emitter")]
        public VfxSimTarget simulation = VfxSimTarget.Gpu;
        [Range(1, 1048576)] public int maxParticles = 1000;

        [Header("Spawn")]
        [Min(0)] public float rateMin = 50f;
        [Min(0)] public float rateMax = 50f;
        [Range(0, 1)] public float spawnProbability = 1f;
        [Min(0.001f)] public float loopDuration = 1f;
        [Min(0)] public float loopDelay;
        [Tooltip("Wait only before the first loop.")]
        public bool delayFirstLoopOnly;
        [Tooltip("0 = forever.")]
        [Min(0)] public int loopCount;
        public List<VfxBurst> bursts = new List<VfxBurst>();

        [Header("Initialize")]
        [Min(0)] public float lifetimeMin = 1f;
        [Min(0.001f)] public float lifetimeMax = 2f;
        public Color colorMin = Color.white;
        public Color colorMax = Color.white;
        [Tooltip("Blend between the two colours; off = each channel is random on its own.")]
        public bool uniformColor = true;
        public bool uniformSize = true;
        public Vector2 sizeMin = new Vector2(0.1f, 0.1f);
        public Vector2 sizeMax = new Vector2(0.2f, 0.2f);
        [Tooltip("Degrees.")] public float rotationMin;
        [Tooltip("Degrees.")] public float rotationMax;
        [Tooltip("Degrees per second.")] public float rotationRateMin;
        [Tooltip("Degrees per second.")] public float rotationRateMax;
        [Min(0)] public float massMin = 1f;
        [Min(0)] public float massMax = 1f;

        [Header("Location")]
        public VfxShape shape = new VfxShape();

        [Header("Velocity")]
        public Vector3 velocityMin;
        public Vector3 velocityMax;
        public bool coneVelocity = true;
        public Vector3 coneAxis = Vector3.up;
        [Tooltip("Degrees across the whole cone.")]
        [Range(0, 360)] public float coneAngle = 40f;
        [Tooltip("Degrees across the empty middle; 0 = a solid cone.")]
        [Range(0, 360)] public float coneInnerAngle;
        [Min(0)] public float coneSpeedMin = 3f;
        [Min(0)] public float coneSpeedMax = 5f;
        [Range(0, 1)] public float coneFalloff;
        public bool pointVelocity;
        public Vector3 pointOrigin;
        public float pointSpeedMin = 1f;
        public float pointSpeedMax = 2f;

        [Header("Forces")]
        [Tooltip("World space.")] public Vector3 gravity = new Vector3(0, -9.81f, 0);
        [Min(0)] public float dragMin;
        [Min(0)] public float dragMax;
        [Tooltip("Local-space force; divided by mass.")] public Vector3 accelerationMin;
        public Vector3 accelerationMax;
        public float windScale = 1f;

        [Header("Over life")]
        public bool useColorOverLife;
        public Gradient colorOverLife = new Gradient();
        public bool useSizeOverLife;
        public AnimationCurve sizeOverLife = AnimationCurve.Linear(0, 1, 1, 0);
        public bool useSizeBySpeed;
        public AnimationCurve sizeBySpeed = AnimationCurve.Linear(0, 1, 1, 2);
        public float sizeBySpeedMin;
        public float sizeBySpeedMax = 10f;

        [Header("Flipbook")]
        [Range(1, 64)] public int columns = 1;
        [Range(1, 64)] public int rows = 1;
        [Tooltip("Frames per second; 0 = once over the lifetime.")] public float frameRate;
        public bool randomStartFrame;

        [Header("Render")]
        public VfxRenderer renderer = VfxRenderer.Sprite;
        public Material material;
        public Mesh mesh;
        public VfxFacing facing = VfxFacing.Camera;
        public Vector3 facingAxis = Vector3.up;
        [Tooltip("Seconds of velocity added to a velocity-aligned sprite's length.")] public float velocityStretch = 0.05f;
        public Vector3 meshScaleMin = Vector3.one;
        public Vector3 meshScaleMax = Vector3.one;
        public bool uniformMeshScale = true;
        public bool useMeshScaleOverLife;
        public AnimationCurve meshScaleOverLife = AnimationCurve.Linear(0, 1, 1, 0);
        [Tooltip("Degrees per second.")] public Vector3 meshSpinMin;
        [Tooltip("Degrees per second.")] public Vector3 meshSpinMax;
        public Bounds bounds = new Bounds(Vector3.zero, new Vector3(10, 10, 10));
    }

    [CreateAssetMenu(menuName = "AGES/VFX/Effect", fileName = "NewVfxEffect")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public class VfxEffect : ScriptableObject
    {
        public List<VfxEmitter> emitters = new List<VfxEmitter> { new VfxEmitter() };

        /// <summary>Raised when the asset changes, so registrations are refreshed.</summary>
        public static event Action<VfxEffect> Changed;

        void OnValidate() => Changed?.Invoke(this);
        public void NotifyChanged() => Changed?.Invoke(this);
    }
}
