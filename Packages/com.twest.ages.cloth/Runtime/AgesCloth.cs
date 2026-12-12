// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Cloth
{
    /// <summary>Per-instance overrides of a few settings, applied over the settings asset.</summary>
    [Serializable]
    public sealed class ClothOverrides
    {
        [Tooltip("Replace the settings asset's gravity scale with the value below for this instance.")]
        public bool overrideGravityScale;
        [Tooltip("Multiplier on the scene's gravity; 1 is normal, 0 is weightless.")]
        public float gravityScale = 1;
        [Tooltip("Replace the settings asset's damping with the value below for this instance.")]
        public bool overrideDamping;
        [Tooltip("Damping of every particle's velocity, 0 to 1; higher makes the cloth settle faster.")]
        [Range(0, 1)] public float damping = 0.01f;
        [Tooltip("Replace the settings asset's friction with the value below for this instance.")]
        public bool overrideFriction;
        [Tooltip("Friction against collision shapes; 0 slides freely, higher grips more.")]
        [Min(0)] public float friction = 0.8f;
        [Tooltip("Replace the settings asset's collision thickness with the value below for this instance.")]
        public bool overrideThickness;
        [Tooltip("Collision thickness in meters; larger keeps the cloth further from colliders.")]
        [Min(0), AgesUnit("m")] public float collisionThickness = 0.01f;
        [Tooltip("Replace the settings asset's air drag with the value below for this instance.")]
        public bool overrideDrag;
        [Tooltip("Air drag, 0 to 1; higher makes wind push the cloth harder and slows it in still air.")]
        [Range(0, 1)] public float drag = 0.07f;
        [Tooltip("Replace the settings asset's aerodynamic lift with the value below for this instance.")]
        public bool overrideLift;
        [Tooltip("Aerodynamic lift, 0 to 1; higher makes moving air lift the cloth more.")]
        [Range(0, 1)] public float lift = 0.05f;

        public bool Any => overrideGravityScale || overrideDamping || overrideFriction || overrideThickness || overrideDrag || overrideLift;

        public void Apply(ref AgesClothConfig c)
        {
            if (overrideGravityScale) c.gravity_scale = gravityScale;
            if (overrideDamping) c.damping_coefficient = damping;
            if (overrideFriction) c.friction_coefficient = friction;
            if (overrideThickness) c.collision_thickness = collisionThickness;
            if (overrideDrag) c.drag = new AgesClothWeighted { low = drag, high = drag };
            if (overrideLift) c.lift = new AgesClothWeighted { low = lift, high = lift };
        }
    }

    /// <summary>
    /// Simulates the cloth of a SkinnedMeshRenderer from a cooked AgesClothAsset. Colliders are
    /// AgesClothShape components; wind is AgesClothWind; PhysX colliders can act as world colliders.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // scratch list, cleared by every use
    [DisallowMultipleComponent]
    [RequireComponent(typeof(SkinnedMeshRenderer))]
    [AddComponentMenu("AGES/Cloth/Cloth")]
    [Icon("Packages/com.twest.ages.cloth/Editor/Icons/AgesCloth.png")]
    [HelpURL("Packages/com.twest.ages.cloth/Documentation~/index.md")]
    public sealed class AgesCloth : MonoBehaviour
    {
        [Tooltip("Cooked cloth asset this component simulates.")]
        public AgesClothAsset asset;
        [Tooltip("Empty: the asset's default settings.")]
        public AgesClothSettings settings;
        [Tooltip("Per-instance values that replace chosen settings from the settings asset.")]
        public ClothOverrides overrides = new ClothOverrides();
        [Tooltip("Collision shapes this cloth uses.")]
        public List<AgesClothShape> shapes = new List<AgesClothShape>();
        [Tooltip("Also use every AgesClothShape under the skeleton's root.")]
        public bool autoShapes = true;
        [Min(0), Tooltip("Simulation LOD.")]
        public int lod;
        [Tooltip("Off: the simulation pauses and keeps its last shape.")]
        public bool simulate = true;
        [Range(0, 1), Tooltip("How much of the object's motion becomes cloth velocity (1 = all of it).")]
        public float velocityScale = 1;
        [Min(0), AgesUnit("m"), Tooltip("Teleport if the reference bone moves further than this in one frame. 0 = off.")]
        public float teleportDistance = 1.5f;
        [Min(0), AgesUnit("°"), Tooltip("Teleport if the reference bone turns more than this in one frame. 0 = off.")]
        public float teleportRotation;
        [Tooltip("An automatic teleport also resets the cloth to the animation pose.")]
        public bool resetAfterTeleport;
        [Tooltip("PhysX layers whose sphere, capsule, box and convex colliders the cloth collides with.")]
        public LayerMask worldCollision;
        [Tooltip("Extra distance in meters around the cloth searched for world colliders; larger finds more but costs more.")]
        [Min(0), AgesUnit("m")] public float worldQueryPadding = 0.2f;
        [Tooltip("Keep simulating while no camera sees the cloth.")]
        public bool updateWhenOffscreen = true;
        [Tooltip("Stop simulating (and skinning) the cloth once it has come to rest and nothing changes: its bones, the wind, its settings and shapes. It wakes as soon as something does.")]
        public bool allowSleep = true;
        [Min(0), AgesUnit("m/s"), Tooltip("A sleeping cloth wakes when the wind at it changes by more than this; gusts weaker than this leave it asleep.")]
        public float sleepWindSpeed = 0.5f;
        [Tooltip("Beyond this distance in meters from the nearest camera the cloth is simulated every other frame (with the time of both). 0 simulates every frame at any distance.")]
        [Min(0), AgesUnit("m")] public float halfRateDistance = 15f;
        [Tooltip("Beyond this distance in meters from the nearest camera the cloth is not simulated (it stays posed by its animation). 0 never stops it.")]
        [Min(0), AgesUnit("m")] public float stopDistance = 0f;

        /// <summary>Bumped on inspector edits.</summary>
        public int Version { get; private set; }

        internal ClothBody Body;
        internal ClothScheduler Owner;
        internal uint PendingStepFlags;
        internal bool PendingReset;

        public SkinnedMeshRenderer Renderer => GetComponent<SkinnedMeshRenderer>();
        /// <summary>True while the library holds an instance for this component.</summary>
        public bool IsSimulating => Body != null && Body.Created;
        public AgesClothInstance Instance => Body?.Handle ?? default;
        /// <summary>AGES_CLOTH_STATE_* of the last step.</summary>
        public uint LastFlags => Body?.LastFlags ?? 0;
        public Bounds WorldBounds => Body?.WorldBounds ?? Renderer.bounds;
        /// <summary>Why the instance could not be created, or null.</summary>
        public string Error { get; internal set; }

        /// <summary>Move with the character without inertia on the next step; optionally restart from the pose.</summary>
        public void Teleport(bool reset = false) =>
            PendingStepFlags |= reset ? AgesClothH.AGES_CLOTH_STEP_TELEPORT_RESET : AgesClothH.AGES_CLOTH_STEP_TELEPORT;

        /// <summary>Restart the simulation from the animation pose on the next step.</summary>
        public void Reset() => PendingReset = true;

        public void MarkChanged() => Version++;
        void OnValidate() => Version++;

        void OnEnable()
        {
            if (Application.isPlaying) AgesClothWorld.Instance.Scheduler.Add(this);
        }

        void OnDisable() => Owner?.Remove(this);

        /// <summary>
        /// World-space debug lines of the last step (AGES_CLOTH_DEBUG_* bits). Returns how many were
        /// written into <paramref name="into"/>. Call between frames (after the scheduler's Finish).
        /// </summary>
        public unsafe int DebugLines(uint what, Unity.Collections.NativeArray<AgesClothDebugLine> into)
        {
            if (!IsSimulating || !into.IsCreated) return 0;
            Owner.Finish();
            var system = ClothSystem.Handle;
            uint count = 0;
            var lines = (AgesClothDebugLine*)Unity.Collections.LowLevel.Unsafe.NativeArrayUnsafeUtility.GetUnsafePtr(into);
            int r = system.Api.debug_lines(system.Context, Body.Handle, what, lines, (uint)into.Length, &count);
            return r < 0 && r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL ? 0 : Mathf.Min((int)count, into.Length);
        }

        static readonly List<AgesClothShape> s_Found = new List<AgesClothShape>();

        /// <summary>The explicit shapes plus (with autoShapes) those under the skeleton root.</summary>
        public void CollectShapes(List<AgesClothShape> result)
        {
            result.Clear();
            foreach (var s in shapes)
                if (s && s.enabled && s.gameObject.activeInHierarchy && !result.Contains(s))
                    result.Add(s);
            if (!autoShapes) return;
            var smr = Renderer;
            var root = smr.rootBone ? smr.rootBone : transform;
            root.GetComponentsInChildren(s_Found); // the list overload does not allocate
            foreach (var s in s_Found)
                if (s.enabled && !result.Contains(s))
                    result.Add(s);
        }
    }
}
