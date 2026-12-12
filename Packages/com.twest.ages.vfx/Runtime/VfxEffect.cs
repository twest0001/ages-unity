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
        [Tooltip("Shape particles spawn in: point, sphere, box, cylinder, or ring.")]
        public VfxShapeType type = VfxShapeType.Point;
        [Tooltip("Spawn only on the surface of the shape instead of throughout its volume.")]
        public bool surfaceOnly;
        [Tooltip("Sphere: x radius. Box: half extents. Cylinder: x radius, y half height. Ring: x outer, y inner radius.")]
        public Vector3 size = new Vector3(0.5f, 0.5f, 0.5f);
        [Tooltip("Offset of the shape from the effect's origin, in meters.")]
        public Vector3 offset;
        [Tooltip("Axis the shape is aligned to, in the effect's local space.")]
        public Vector3 axis = Vector3.up;
    }

    /// <summary>One emitter. Positions and directions are local to the instance, except gravity.</summary>
    [Serializable]
    public class VfxEmitter
    {
        [Tooltip("Name of the emitter, shown in the list.")]
        public string name = "Emitter";
        [Tooltip("Turn the emitter off to skip it without deleting it.")]
        public bool enabled = true;

        [Header("Emitter")]
        [Tooltip("Run the particle simulation on the CPU or on the GPU.")]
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
        [Tooltip("Bursts of particles spawned at set times, in addition to the continuous rate.")]
        public List<VfxBurst> bursts = new List<VfxBurst>();

        [Header("Initialize")]
        [Min(0)] public float lifetimeMin = 1f;
        [Min(0.001f)] public float lifetimeMax = 2f;
        [Tooltip("Particle color at spawn; each particle picks between this and the maximum.")]
        public Color colorMin = Color.white;
        [Tooltip("Highest particle color at spawn; each particle picks between the minimum and this.")]
        public Color colorMax = Color.white;
        [Tooltip("Blend between the two colors; off = each channel is random on its own.")]
        public bool uniformColor = true;
        [Tooltip("Use the same random value for width and height so particles keep their proportions.")]
        public bool uniformSize = true;
        [Tooltip("Smallest particle size at spawn, in meters.")]
        public Vector2 sizeMin = new Vector2(0.1f, 0.1f);
        [Tooltip("Largest particle size at spawn, in meters.")]
        public Vector2 sizeMax = new Vector2(0.2f, 0.2f);
        [Tooltip("Degrees.")] public float rotationMin;
        [Tooltip("Degrees.")] public float rotationMax;
        [Tooltip("Degrees per second.")] public float rotationRateMin;
        [Tooltip("Degrees per second.")] public float rotationRateMax;
        [Min(0)] public float massMin = 1f;
        [Min(0)] public float massMax = 1f;

        [Header("Location")]
        [Tooltip("Region the particles spawn in.")]
        public VfxShape shape = new VfxShape();

        [Header("Velocity")]
        [Tooltip("Smallest starting velocity of each particle in meters per second, for each axis.")]
        public Vector3 velocityMin;
        [Tooltip("Largest starting velocity of each particle in meters per second, for each axis.")]
        public Vector3 velocityMax;
        [Tooltip("Spawn particles moving away in a cone instead of using the velocity range.")]
        public bool coneVelocity = true;
        [Tooltip("Direction the cone points, in the effect's local space.")]
        public Vector3 coneAxis = Vector3.up;
        [Tooltip("Degrees across the whole cone.")]
        [Range(0, 360)] public float coneAngle = 40f;
        [Tooltip("Degrees across the empty middle; 0 = a solid cone.")]
        [Range(0, 360)] public float coneInnerAngle;
        [Min(0)] public float coneSpeedMin = 3f;
        [Min(0)] public float coneSpeedMax = 5f;
        [Range(0, 1)] public float coneFalloff;
        [Tooltip("Spawn particles moving away from a point instead of using the cone or velocity range.")]
        public bool pointVelocity;
        [Tooltip("Point particles move away from, in the effect's local space.")]
        public Vector3 pointOrigin;
        [Tooltip("Smallest speed away from the point, in meters per second.")]
        public float pointSpeedMin = 1f;
        [Tooltip("Largest speed away from the point, in meters per second.")]
        public float pointSpeedMax = 2f;

        [Header("Forces")]
        [Tooltip("World space.")] public Vector3 gravity = new Vector3(0, -9.81f, 0);
        [Min(0)] public float dragMin;
        [Min(0)] public float dragMax;
        [Tooltip("Local-space force; divided by mass.")] public Vector3 accelerationMin;
        [Tooltip("Largest local-space force applied to each particle; divided by mass.")]
        public Vector3 accelerationMax;
        [Tooltip("How strongly wind pushes the particles; 0 ignores wind and 1 is full wind.")]
        public float windScale = 1f;

        [Header("Over life")]
        [Tooltip("Change the particle color over its lifetime using the gradient below.")]
        public bool useColorOverLife;
        [Tooltip("Color multiplier over the particle's life, from spawn on the left to death on the right.")]
        public Gradient colorOverLife = new Gradient();
        [Tooltip("Change the particle size over its lifetime using the curve below.")]
        public bool useSizeOverLife;
        [Tooltip("Size multiplier over the particle's life, from spawn on the left to death on the right.")]
        public AnimationCurve sizeOverLife = AnimationCurve.Linear(0, 1, 1, 0);
        [Tooltip("Change the particle size with its speed using the curve below.")]
        public bool useSizeBySpeed;
        [Tooltip("Size multiplier over the speed range below, from slowest on the left to fastest on the right.")]
        public AnimationCurve sizeBySpeed = AnimationCurve.Linear(0, 1, 1, 2);
        [Tooltip("Speed in meters per second where the size by speed curve starts.")]
        public float sizeBySpeedMin;
        [Tooltip("Speed in meters per second where the size by speed curve ends.")]
        public float sizeBySpeedMax = 10f;

        [Header("Flipbook")]
        [Range(1, 64)] public int columns = 1;
        [Range(1, 64)] public int rows = 1;
        [Tooltip("Frames per second; 0 = once over the lifetime.")] public float frameRate;
        [Tooltip("Start each particle on a random frame of the flipbook.")]
        public bool randomStartFrame;

        [Header("Render")]
        [Tooltip("Draw particles as camera-facing sprites or as meshes.")]
        public VfxRenderer renderer = VfxRenderer.Sprite;
        [Tooltip("Material used to draw the particles.")]
        public Material material;
        [Tooltip("Mesh drawn for each particle when rendering meshes.")]
        public Mesh mesh;
        [Tooltip("How sprites turn: toward the camera, along their velocity, or around an axis.")]
        public VfxFacing facing = VfxFacing.Camera;
        [Tooltip("Axis sprites turn around when facing is set to axis, in the effect's local space.")]
        public Vector3 facingAxis = Vector3.up;
        [Tooltip("Seconds of velocity added to a velocity-aligned sprite's length.")] public float velocityStretch = 0.05f;
        [Tooltip("Smallest mesh scale at spawn on each axis.")]
        public Vector3 meshScaleMin = Vector3.one;
        [Tooltip("Largest mesh scale at spawn on each axis.")]
        public Vector3 meshScaleMax = Vector3.one;
        [Tooltip("Use the same random value on all axes so meshes keep their proportions.")]
        public bool uniformMeshScale = true;
        [Tooltip("Change the mesh scale over its lifetime using the curve below.")]
        public bool useMeshScaleOverLife;
        [Tooltip("Mesh scale multiplier over the particle's life, from spawn on the left to death on the right.")]
        public AnimationCurve meshScaleOverLife = AnimationCurve.Linear(0, 1, 1, 0);
        [Tooltip("Degrees per second.")] public Vector3 meshSpinMin;
        [Tooltip("Degrees per second.")] public Vector3 meshSpinMax;
        [Tooltip("Bounds in meters, used for culling; make them large enough to hold all particles.")]
        public Bounds bounds = new Bounds(Vector3.zero, new Vector3(10, 10, 10));
    }

    [CreateAssetMenu(menuName = "AGES/VFX/Effect", fileName = "NewVfxEffect")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.vfx/Editor/Icons/AgesVfxAsset.png")]
    public class VfxEffect : ScriptableObject
    {
        public List<VfxEmitter> emitters = new List<VfxEmitter> { new VfxEmitter() };

        /// <summary>Raised when the asset changes, so registrations are refreshed.</summary>
        public static event Action<VfxEffect> Changed;

        void OnValidate() => Changed?.Invoke(this);
        public void NotifyChanged() => Changed?.Invoke(this);
    }
}
