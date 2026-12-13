// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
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
    /// At runtime, particles can be pinned to points, transforms or rigidbodies (<see cref="AddPin"/>)
    /// with a force readback and a break force, edges can tear past a stretch limit
    /// (<see cref="tearStretch"/>), and particle positions can be read and written for gameplay and
    /// network sync (<see cref="ReadParticles"/>, <see cref="WriteParticles"/>).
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
        [Header("Tearing")]
        [Min(0), Tooltip("An edge tears when it is stretched past this many times its rest length (for example 1.8). 0 turns tearing off. Edges at a runtime pin never tear: the pin's break force decides there.")]
        public float tearStretch;
        [Range(1, 64), Tooltip("Most edges that may tear in one frame; lower makes a rip grow more slowly.")]
        public int maxTearsPerFrame = 8;
        [Tooltip("Stop drawing the parts of the cloth that tore away (works best when the render mesh and the simulation mesh match closely).")]
        public bool hideTornTriangles = true;

        /// <summary>A runtime pin let go because its force passed its break force. Raised on the main thread after the frame's step.</summary>
        public event Action<AgesCloth, ClothPinBreak> PinBroke;
        /// <summary>An edge tore (from stretch or <see cref="TearEdges"/>). Raised on the main thread after the frame's step.</summary>
        public event Action<AgesCloth, ClothTear> Torn;

        /// <summary>Bumped on inspector edits.</summary>
        public int Version { get; private set; }

        internal ClothBody Body;
        internal ClothScheduler Owner;
        internal uint PendingStepFlags;
        internal bool PendingReset;
        internal readonly List<ClothPinSlot> Pins = new List<ClothPinSlot>();
        internal bool PinsChanged;
        internal bool PendingRepair;
        internal readonly List<int> PendingTears = new List<int>();
        internal readonly List<ClothTear> TearList = new List<ClothTear>();
        int _pullPins;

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

        // ---- runtime pins ------------------------------------------------------

        /// <summary>
        /// Pins simulation particle <paramref name="particle"/> (active LOD) at a world point and returns the pin's id.
        /// <paramref name="strength"/> (0 to 1) is how hard it pulls (1 = rigid); the particle moves freely within
        /// <paramref name="maxDistance"/> metres of the target; the pin lets go when its force passes
        /// <paramref name="breakForce"/> newtons (0 = never). Pins act on particles the asset leaves free: cook a cloth
        /// that is pinned only at runtime with no painted pins (max distance above 0 everywhere).
        /// </summary>
        public int AddPin(int particle, Vector3 worldTarget, float strength = 1, float maxDistance = 0, float breakForce = 0)
        {
            int id = Pins.FindIndex(p => !p.used);
            if (id < 0) { id = Pins.Count; Pins.Add(new ClothPinSlot()); }
            if (id >= AgesClothH.AGES_CLOTH_MAX_PINS) throw new InvalidOperationException("too many cloth pins");
            var slot = Pins[id];
            slot.used = true;
            slot.particle = particle;
            slot.target = worldTarget;
            slot.strength = Mathf.Clamp(strength, 0.001f, 1);
            slot.maxDistance = Mathf.Max(0, maxDistance);
            slot.breakForce = Mathf.Max(0, breakForce);
            slot.follow = null;
            slot.body = null;
            slot.local = Vector3.zero;
            slot.pullBody = false;
            slot.teleport = slot.rearm = true;
            slot.state = default;
            PinsChanged = true;
            CountPullPins();
            return id;
        }

        /// <summary>Pins the particle nearest to <paramref name="worldPoint"/> there; returns the pin id, or -1 if none is within <paramref name="searchRadius"/>.</summary>
        public int AddPinNearest(Vector3 worldPoint, float searchRadius = float.PositiveInfinity, float strength = 1, float maxDistance = 0, float breakForce = 0)
        {
            int particle = FindNearestParticle(worldPoint, searchRadius);
            return particle < 0 ? -1 : AddPin(particle, worldPoint, strength, maxDistance, breakForce);
        }

        /// <summary>Removes a pin; the particle is free again.</summary>
        public void RemovePin(int pin)
        {
            if (!ValidPin(pin)) return;
            Pins[pin].used = false;
            Pins[pin].follow = null;
            Pins[pin].body = null;
            PinsChanged = true;
            CountPullPins();
        }

        /// <summary>Removes every runtime pin.</summary>
        public void ClearPins()
        {
            foreach (var p in Pins) { p.used = false; p.follow = null; p.body = null; }
            PinsChanged = true;
            _pullPins = 0;
        }

        /// <summary>Moves a pin's target (world). The particle glides there over the next step; <paramref name="teleport"/> jumps.</summary>
        public void SetPinTarget(int pin, Vector3 worldTarget, bool teleport = false)
        {
            if (!ValidPin(pin)) return;
            var slot = Pins[pin];
            slot.follow = null;
            slot.body = null;
            slot.target = worldTarget;
            slot.teleport |= teleport;
            PinsChanged = true;
            CountPullPins();
        }

        /// <summary>The pin follows a point of <paramref name="target"/> (in its local space) every frame.</summary>
        public void AttachPin(int pin, Transform target, Vector3 localOffset = default)
        {
            if (!ValidPin(pin)) return;
            var slot = Pins[pin];
            slot.follow = target;
            slot.body = null;
            slot.local = localOffset;
            slot.pullBody = false;
            PinsChanged = true;
            CountPullPins();
        }

        /// <summary>
        /// The pin follows a point of <paramref name="body"/> (in its local space). With <paramref name="pullBody"/>, the
        /// cloth pulls back on the body at that point with the pin's force every physics step (two-way coupling).
        /// </summary>
        public void AttachPin(int pin, Rigidbody body, Vector3 localOffset = default, bool pullBody = true)
        {
            if (!ValidPin(pin)) return;
            var slot = Pins[pin];
            slot.follow = null;
            slot.body = body;
            slot.local = localOffset;
            slot.pullBody = pullBody;
            PinsChanged = true;
            CountPullPins();
        }

        /// <summary>Changes how a pin holds: strength 0 to 1, free radius in metres, break force in newtons (0 = never).</summary>
        public void SetPinLimits(int pin, float strength, float maxDistance, float breakForce)
        {
            if (!ValidPin(pin)) return;
            var slot = Pins[pin];
            slot.strength = Mathf.Clamp(strength, 0.001f, 1);
            slot.maxDistance = Mathf.Max(0, maxDistance);
            slot.breakForce = Mathf.Max(0, breakForce);
            PinsChanged = true;
        }

        /// <summary>A pin that broke holds again (from where its target is now).</summary>
        public void RearmPin(int pin)
        {
            if (!ValidPin(pin)) return;
            Pins[pin].rearm = true;
            PinsChanged = true;
        }

        /// <summary>The pin's state after the last simulated frame. False for an unknown id.</summary>
        public bool TryGetPin(int pin, out ClothPinState state)
        {
            state = ValidPin(pin) ? Pins[pin].state : default;
            return ValidPin(pin);
        }

        /// <summary>The simulation particle a pin holds, or -1.</summary>
        public int PinParticle(int pin) => ValidPin(pin) ? Pins[pin].particle : -1;

        /// <summary>Number of pin ids in use.</summary>
        public int PinCount { get { int n = 0; foreach (var p in Pins) if (p.used) n++; return n; } }

        bool ValidPin(int pin) => pin >= 0 && pin < Pins.Count && Pins[pin].used;

        void CountPullPins()
        {
            _pullPins = 0;
            foreach (var p in Pins) if (p.used && p.body && p.pullBody) _pullPins++;
        }

        internal void RaisePinBroke(ClothPinBreak e) => PinBroke?.Invoke(this, e);
        internal void RaiseTorn(ClothTear e) => Torn?.Invoke(this, e);

        // Two-way coupling: the cloth pulls on rigidbodies that hold its pins.
        void FixedUpdate()
        {
            if (_pullPins == 0) return;
            foreach (var p in Pins)
            {
                if (!p.used || !p.pullBody || !p.body || p.state.status != ClothPinStatus.Holding) continue;
                p.body.AddForceAtPosition(-p.state.force, p.body.transform.TransformPoint(p.local), ForceMode.Force);
            }
        }

        // ---- tearing -----------------------------------------------------------

        /// <summary>Every edge torn so far, oldest first (the active LOD). Send the pairs to other machines and replay them with <see cref="TearEdges"/>.</summary>
        public IReadOnlyList<ClothTear> Tears => TearList;

        /// <summary>Tears edges given as particle pairs (a0, b0, a1, b1, ...), for example replayed from another machine. Applied before the next step.</summary>
        public void TearEdges(IReadOnlyList<int> pairs)
        {
            for (int i = 0; i + 1 < pairs.Count; i += 2) { PendingTears.Add(pairs[i]); PendingTears.Add(pairs[i + 1]); }
        }

        /// <summary>Render triangles not drawn because they tore away (<see cref="hideTornTriangles"/>).</summary>
        public int HiddenTriangleCount => Body?.Render?.HiddenTriangleCount ?? 0;

        /// <summary>Mends every torn edge before the next step.</summary>
        public void RepairTears()
        {
            PendingRepair = true;
            PendingTears.Clear();
        }

        // ---- particles ---------------------------------------------------------

        /// <summary>Simulation particles of the active LOD (0 before the instance exists).</summary>
        public int ParticleCount => Body != null && Body.Created && asset ? asset.lods[Mathf.Clamp(Body.Lod, 0, asset.lods.Count - 1)].VertexCount : 0;

        /// <summary>
        /// Copies the simulation particles of the active LOD after the last step into <paramref name="into"/> (world or
        /// the cloth's local space) without allocating. Returns the number written, 0 when the cloth is not simulating
        /// or the array is too small.
        /// </summary>
        public unsafe int ReadParticles(NativeArray<Vector3> into, Space space = Space.World)
        {
            if (!IsSimulating || !into.IsCreated) return 0;
            Owner.Finish();
            var view = new AgesView { data = NativeArrayUnsafeUtility.GetUnsafePtr(into), count = (ulong)into.Length, stride = (uint)sizeof(Vector3) };
            uint count = 0;
            var system = ClothSystem.Handle;
            int r = system.Api.instance_read_particles(system.Context, Body.Handle,
                space == Space.World ? AgesClothH.AGES_CLOTH_SPACE_WORLD : AgesClothH.AGES_CLOTH_SPACE_COMPONENT, &view, null, &count);
            return r < 0 ? 0 : (int)count;
        }

        /// <summary>One particle's world position after the last step (from a copy made at most once per frame).</summary>
        public Vector3 GetParticlePosition(int particle)
        {
            var all = Body?.Particles();
            return all.HasValue && particle >= 0 && particle < all.Value.Length ? all.Value[particle] : transform.position;
        }

        /// <summary>The particle nearest to a world point, or -1 if none is within <paramref name="maxDistance"/>.</summary>
        public int FindNearestParticle(Vector3 worldPoint, float maxDistance = float.PositiveInfinity)
        {
            int best = -1;
            float bestD = maxDistance * maxDistance;
            var all = Body?.Particles();
            if (all.HasValue && all.Value.Length > 0)
            {
                var a = all.Value;
                for (int i = 0; i < a.Length; i++) { float d = (a[i] - worldPoint).sqrMagnitude; if (d < bestD) { bestD = d; best = i; } }
                return best;
            }
            if (!asset || asset.lods.Count == 0) return -1;   // not simulated yet: the asset's rest pose
            var rest = asset.lods[Mathf.Clamp(lod, 0, asset.lods.Count - 1)].positions;
            var m = transform.localToWorldMatrix;
            for (int i = 0; i < rest.Length; i++) { float d = (m.MultiplyPoint3x4(rest[i]) - worldPoint).sqrMagnitude; if (d < bestD) { bestD = d; best = i; } }
            return best;
        }

        /// <summary>
        /// Overwrites the simulation particles (world or local positions; velocities in m/s, world axes, optional) of the
        /// active LOD, for network correction. Particles the asset fixes are skipped. False before the first step or on a
        /// count mismatch.
        /// </summary>
        public unsafe bool WriteParticles(NativeArray<Vector3> positions, NativeArray<Vector3> velocities = default, Space space = Space.World)
        {
            if (!IsSimulating || !positions.IsCreated) return false;
            Owner.Finish();
            var p = new AgesCview { data = NativeArrayUnsafeUtility.GetUnsafeReadOnlyPtr(positions), count = (ulong)positions.Length, stride = (uint)sizeof(Vector3) };
            var v = velocities.IsCreated
                ? new AgesCview { data = NativeArrayUnsafeUtility.GetUnsafeReadOnlyPtr(velocities), count = (ulong)velocities.Length, stride = (uint)sizeof(Vector3) }
                : default;
            var system = ClothSystem.Handle;
            system.Complete();
            int r = system.Api.instance_write_particles(system.Context, Body.Handle,
                space == Space.World ? AgesClothH.AGES_CLOTH_SPACE_WORLD : AgesClothH.AGES_CLOTH_SPACE_COMPONENT, &p, velocities.IsCreated ? &v : null);
            if (r >= 0) { Body.Disturbed = true; Body.InvalidateParticles(); }
            return r >= 0;
        }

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
