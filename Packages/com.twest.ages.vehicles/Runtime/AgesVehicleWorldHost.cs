// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using Ages.EditorKit;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Profiling;
using UnityEngine;
using UnityEngine.SceneManagement;
using Debug = UnityEngine.Debug;

namespace Ages.Vehicles
{
    /// <summary>
    /// The per-scene vehicle driver (the component form of an ages_vehicle world). Each
    /// fixed step: gather bodies, step_begin, wheel queries (job), RaycastCommand and
    /// SpherecastCommand batches, hits, simulate (job), apply forces, step_end, events.
    /// Created on demand; add one yourself to change its settings.
    /// </summary>
    [AddComponentMenu("AGES/Vehicles/Vehicle World")]
    [DefaultExecutionOrder(-100)]
    [Icon("Packages/com.twest.ages.vehicles/Editor/Icons/AgesVehicleWorldHost.png")]
    [HelpURL("Packages/com.twest.ages.vehicles/Documentation~/index.md")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class AgesVehicleWorldHost : MonoBehaviour
    {
        const int MaxHits = 4; // per trace: room to skip the vehicle's own colliders

        [Min(0), Tooltip("Friction of colliders without a Vehicle Surface or physics material.")]
        public float defaultFriction = 0.7f;
        [Min(1), Tooltip("Vehicles per job batch.")]
        public int vehiclesPerJob = 8;
        [AgesUnit("events"), Tooltip("Native event queue size; the oldest are dropped beyond it.")]
        public int eventCapacity = 4096;

        static readonly List<AgesVehicleWorldHost> s_Live = new List<AgesVehicleWorldHost>();
        public static IReadOnlyList<AgesVehicleWorldHost> Live => s_Live;

        static readonly ProfilerMarker s_StepMarker = new ProfilerMarker("AGES.Vehicles.Step");
        static readonly ProfilerMarker s_TraceMarker = new ProfilerMarker("AGES.Vehicles.Traces");

        struct SurfaceInfo
        {
            public Rigidbody Body;
            public float Friction;
            public uint Id;
        }

        ulong _world;
        ulong _nextUser = 1;
        readonly List<AgesWheeledVehicle> _vehicles = new List<AgesWheeledVehicle>();
        readonly List<AgesWheeledVehicle> _stepping = new List<AgesWheeledVehicle>();
        readonly Dictionary<ulong, AgesWheeledVehicle> _byUser = new Dictionary<ulong, AgesWheeledVehicle>();
        readonly Dictionary<EntityId, SurfaceInfo> _surfaces = new Dictionary<EntityId, SurfaceInfo>();
        int _surfaceVersion;
        bool _subscribed;

        NativeArray<AgesVehicleHandle> _handles;
        NativeArray<AgesVehicleInput> _inputs;
        NativeArray<AgesVehicleBody> _bodies;
        NativeArray<uint> _firstWheel;
        NativeArray<AgesVehicleBodyForce> _forces;
        NativeArray<AgesVehicleWheelQuery> _queries;
        NativeArray<AgesVehicleWheelHit> _hits;
        NativeArray<AgesVehicleWheelState> _wheelStates;
        NativeArray<int> _wheelSlot;
        NativeArray<RaycastCommand> _rays;
        NativeArray<SpherecastCommand> _spheres;
        NativeArray<RaycastHit> _rayHits, _sphereHits;
        NativeArray<int> _rayWheel, _sphereWheel;
        NativeArray<AgesVehicleEvent> _events;
        NativeArray<int> _status;

        public AgesVehicleWorld NativeWorld => new AgesVehicleWorld { id = _world };
        public IReadOnlyList<AgesWheeledVehicle> Vehicles => _vehicles;
        /// <summary>Main-thread time of the last step, jobs included.</summary>
        public double LastStepMilliseconds { get; private set; }
        public int LastWheelCount { get; private set; }
        public long StepCount { get; private set; }
        /// <summary>Raised after each step (telemetry recorders).</summary>
        public event Action<float> Stepped;

        /// <summary>The scene's world, created if the scene has none.</summary>
        public static AgesVehicleWorldHost For(Scene scene)
        {
            foreach (var w in s_Live)
                if (w != null && w.gameObject.scene == scene) return w;
            if (scene.IsValid())
                foreach (var root in scene.GetRootGameObjects())
                {
                    var found = root.GetComponentInChildren<AgesVehicleWorldHost>();
                    if (found != null) return found;
                }
            var go = new GameObject("AGES Vehicle World");
            if (scene.IsValid() && go.scene != scene) SceneManager.MoveGameObjectToScene(go, scene);
            return go.AddComponent<AgesVehicleWorldHost>();
        }

        void OnEnable()
        {
            if (!s_Live.Contains(this)) s_Live.Add(this);
            foreach (var v in _vehicles) // re-enabled
                if (v != null && !v.IsSimulating && EnsureWorld()) v.CreateNative(this, v.User);
        }

        void OnDisable() => Shutdown(keepList: true);

        void OnDestroy() => Shutdown(keepList: false);

        /// <summary>Registers a vehicle and creates its native instance. Called by the component in Play mode.</summary>
        public bool Add(AgesWheeledVehicle vehicle)
        {
            if (vehicle == null) return false;
            if (vehicle.IsSimulating && vehicle.Host == this) return true;
            if (!EnsureWorld()) return false;
            ulong user = _nextUser++;
            if (!vehicle.CreateNative(this, user)) return false;
            if (!_vehicles.Contains(vehicle)) _vehicles.Add(vehicle);
            _byUser[user] = vehicle;
            _surfaces.Clear();
            if (!s_Live.Contains(this)) s_Live.Add(this);
            return true;
        }

        public void Remove(AgesWheeledVehicle vehicle)
        {
            if (!_vehicles.Remove(vehicle)) return;
            _byUser.Remove(vehicle.User);
            var h = VehicleSystem.Handle;
            if (vehicle.HandleId != 0 && _world != 0 && h.IsAttached)
            {
                h.Complete();
                h.Api.vehicle_destroy(h.Context, NativeWorld, vehicle.Handle);
            }
            vehicle.Detach();
        }

        bool EnsureWorld()
        {
            if (_world != 0) return true;
            var h = VehicleSystem.Open();
            if (!_subscribed)
            {
                h.Closed += OnLibraryClosed;
                VehicleSetupBase.Edited += OnSetupEdited;
                _subscribed = true;
            }
            var desc = new AgesVehicleWorldDesc
            {
                size = (uint)sizeof(AgesVehicleWorldDesc),
                version = AgesVehicleH.AGES_VEHICLE_WORLD_DESC_VERSION,
                space = new AgesSpace
                {
                    size = (uint)sizeof(AgesSpace),
                    version = AgesAbiH.AGES_SPACE_VERSION,
                    up = new AgesVec3 { y = 1 },
                    forward = new AgesVec3 { z = 1 },
                    right = new AgesVec3 { x = 1 },
                    handedness = AgesAbiH.AGES_HANDED_LEFT,
                    meters_per_unit = 1f,
                },
                event_capacity = (uint)Mathf.Max(0, eventCapacity),
            };
            AgesVehicleWorld world;
            h.Complete();
            int r = h.Api.world_create(h.Context, &desc, &world);
            AgesHost.DrainLog();
            AgesCore.Check(r, "vehicle world_create");
            _world = world.id;
            return true;
        }

        void OnLibraryClosed()
        {
            _world = 0; // the native world is gone with the library
            foreach (var v in _vehicles)
                if (v != null) v.Detach();
        }

        void OnSetupEdited(VehicleSetupBase asset)
        {
            foreach (var v in _vehicles)
            {
                if (v == null || v.setup == null) continue;
                bool uses = v.setup.References(asset);
                if (!uses && asset is WheelSetupAsset wheel)
                    foreach (var w in v.Wheels) uses |= w != null && w.setup == wheel;
                if (uses) v.SetupDirty = true;
            }
        }

        /// <summary>Destroys the native world and its vehicles. Safe to call twice.</summary>
        public void Shutdown(bool keepList = false)
        {
            if (_subscribed)
            {
                VehicleSystem.Handle.Closed -= OnLibraryClosed;
                VehicleSetupBase.Edited -= OnSetupEdited;
                _subscribed = false;
            }
            var h = VehicleSystem.Handle;
            if (_world != 0 && h.IsAttached)
            {
                h.Complete();
                h.Api.world_destroy(h.Context, NativeWorld);
                AgesHost.DrainLog();
            }
            _world = 0;
            foreach (var v in _vehicles)
                if (v != null) v.Detach();
            if (!keepList)
            {
                _vehicles.Clear();
                _byUser.Clear();
            }
            s_Live.Remove(this);
            Dispose(ref _handles); Dispose(ref _inputs); Dispose(ref _bodies); Dispose(ref _firstWheel); Dispose(ref _forces);
            Dispose(ref _queries); Dispose(ref _hits); Dispose(ref _wheelStates); Dispose(ref _wheelSlot);
            Dispose(ref _rays); Dispose(ref _spheres); Dispose(ref _rayHits); Dispose(ref _sphereHits);
            Dispose(ref _rayWheel); Dispose(ref _sphereWheel); Dispose(ref _events); Dispose(ref _status);
        }

        static void Dispose<T>(ref NativeArray<T> a) where T : unmanaged
        {
            if (a.IsCreated) a.Dispose();
            a = default;
        }

        void FixedUpdate() => Step(Time.fixedDeltaTime);

        /// <summary>
        /// One vehicle step with the bodies' current state. Call it before the physics
        /// step that integrates the forces (FixedUpdate does; tools that run
        /// Physics.Simulate themselves call it first).
        /// </summary>
        public void Step(float dt)
        {
            var h = VehicleSystem.Handle;
            if (_world == 0 || dt <= 0 || !h.IsAttached) return;
            long started = Stopwatch.GetTimestamp();
            using var marker = s_StepMarker.Auto();
            h.Complete();

            for (int i = _vehicles.Count - 1; i >= 0; i--)
                if (_vehicles[i] == null) _vehicles.RemoveAt(i);
            for (int i = 0; i < _vehicles.Count; i++)
                if (_vehicles[i].SetupDirty && _vehicles[i].IsSimulating) _vehicles[i].ApplySetup();
            _stepping.Clear();
            for (int i = 0; i < _vehicles.Count; i++)
                if (_vehicles[i].IsSimulating && !_vehicles[i].Body.isKinematic) _stepping.Add(_vehicles[i]);
            int n = _stepping.Count;
            if (n == 0)
            {
                LastStepMilliseconds = 0;
                LastWheelCount = 0;
                return;
            }

            AgesCore.Reserve(ref _handles, n);
            AgesCore.Reserve(ref _inputs, n);
            AgesCore.Reserve(ref _bodies, n);
            AgesCore.Reserve(ref _firstWheel, n);
            AgesCore.Reserve(ref _forces, n);
            AgesCore.Reserve(ref _status, 1);
            for (int i = 0; i < n; i++)
            {
                var v = _stepping[i];
                _handles[i] = v.Handle;
                _inputs[i] = v.ConsumeInput();
                _bodies[i] = v.ConsumeBodyState();
            }
            var step = new AgesVehicleStepDesc
            {
                size = (uint)sizeof(AgesVehicleStepDesc),
                version = AgesVehicleH.AGES_VEHICLE_STEP_DESC_VERSION,
                dt = dt,
                count = (uint)n,
                gravity = VehicleMath.ToAges(Physics.gravity),
                vehicles = (AgesVehicleHandle*)_handles.GetUnsafeReadOnlyPtr(),
                inputs = (AgesVehicleInput*)_inputs.GetUnsafeReadOnlyPtr(),
                bodies = (AgesVehicleBody*)_bodies.GetUnsafeReadOnlyPtr(),
            };
            uint total;
            int r = h.Api.step_begin(h.Context, NativeWorld, &step, (uint*)_firstWheel.GetUnsafePtr(), &total);
            AgesCore.Check(r, "vehicle step_begin");
            bool completed = false;
            try
            {
                int wheels = (int)total;
                LastWheelCount = wheels;
                AgesCore.Reserve(ref _queries, wheels);
                AgesCore.Reserve(ref _hits, wheels);
                AgesCore.Reserve(ref _wheelStates, wheels);
                AgesCore.Reserve(ref _wheelSlot, wheels);
                int batches = (n + vehiclesPerJob - 1) / vehiclesPerJob;
                _status[0] = 0;

                var queries = new VehicleQueriesJob { World = NativeWorld, SlotCount = n, SlotsPerJob = vehiclesPerJob, Queries = _queries, Status = _status };
                var handle = queries.Schedule(batches, 1);
                h.AddDependency(handle);
                h.Complete();
                AgesCore.Check(_status[0], "vehicle wheel_queries_range");

                using (s_TraceMarker.Auto()) Trace(n, wheels);

                var simulate = new VehicleSimulateJob
                {
                    World = NativeWorld, SlotCount = n, SlotsPerJob = vehiclesPerJob,
                    Hits = _hits, Forces = _forces, Wheels = _wheelStates, Status = _status,
                };
                h.AddDependency(simulate.Schedule(batches, 1));
                h.Complete();
                AgesCore.Check(_status[0], "vehicle simulate_range");

                Apply(n);
                completed = true;
            }
            finally
            {
                h.Complete();
                int end = h.Api.step_end(h.Context, NativeWorld);
                if (completed) AgesCore.Check(end, "vehicle step_end");
            }
            DrainEvents(h);
            StepCount++;
            LastStepMilliseconds = (Stopwatch.GetTimestamp() - started) * 1000.0 / Stopwatch.Frequency;
            Stepped?.Invoke(dt);
        }

        void Trace(int n, int wheels)
        {
            AgesCore.Reserve(ref _rays, wheels);
            AgesCore.Reserve(ref _spheres, wheels);
            AgesCore.Reserve(ref _rayWheel, wheels);
            AgesCore.Reserve(ref _sphereWheel, wheels);
            AgesCore.Reserve(ref _rayHits, wheels * MaxHits);
            AgesCore.Reserve(ref _sphereHits, wheels * MaxHits);

            int rays = 0, spheres = 0;
            for (int i = 0; i < n; i++)
            {
                var v = _stepping[i];
                var scene = v.gameObject.scene.IsValid() ? v.gameObject.scene.GetPhysicsScene() : Physics.defaultPhysicsScene;
                var filter = new QueryParameters(v.traceMask, false, QueryTriggerInteraction.Ignore, false);
                int first = (int)_firstWheel[i];
                for (int w = 0; w < v.Wheels.Count && first + w < wheels; w++)
                {
                    int g = first + w;
                    _wheelSlot[g] = i;
                    _hits[g] = default;
                    var q = _queries[g];
                    if (q.distance <= 0) continue;
                    var origin = VehicleMath.ToVector(q.origin);
                    var direction = VehicleMath.ToVector(q.direction);
                    if (q.radius > 0)
                    {
                        _spheres[spheres] = new SpherecastCommand(scene, origin, q.radius, direction, filter, q.distance);
                        _sphereWheel[spheres++] = g;
                    }
                    else
                    {
                        _rays[rays] = new RaycastCommand(scene, origin, direction, filter, q.distance);
                        _rayWheel[rays++] = g;
                    }
                }
            }
            var rayJob = default(JobHandle);
            var sphereJob = default(JobHandle);
            if (rays > 0) rayJob = RaycastCommand.ScheduleBatch(_rays.GetSubArray(0, rays), _rayHits.GetSubArray(0, rays * MaxHits), 16, MaxHits);
            if (spheres > 0) sphereJob = SpherecastCommand.ScheduleBatch(_spheres.GetSubArray(0, spheres), _sphereHits.GetSubArray(0, spheres * MaxHits), 8, MaxHits);
            JobHandle.CombineDependencies(rayJob, sphereJob).Complete();

            if (_surfaceVersion != AgesVehicleSurface.Version)
            {
                _surfaces.Clear();
                _surfaceVersion = AgesVehicleSurface.Version;
            }
            for (int k = 0; k < rays; k++) Resolve(_rayHits, k, _rayWheel[k]);
            for (int k = 0; k < spheres; k++) Resolve(_sphereHits, k, _sphereWheel[k]);
        }

        // The nearest hit of one trace that is not the vehicle itself.
        void Resolve(NativeArray<RaycastHit> results, int command, int wheel)
        {
            var own = _stepping[_wheelSlot[wheel]].Body;
            float best = float.MaxValue;
            var found = default(AgesVehicleWheelHit);
            for (int m = 0; m < MaxHits; m++)
            {
                var hit = results[command * MaxHits + m];
                var id = hit.colliderEntityId;
                if (id == EntityId.None) break;
                if (hit.distance >= best) continue;
                if (!_surfaces.TryGetValue(id, out var surface))
                {
                    var collider = hit.collider;
                    if (collider == null) continue;
                    surface = Describe(collider);
                    _surfaces[id] = surface;
                }
                if (surface.Body != null && surface.Body == own) continue;
                best = hit.distance;
                found = new AgesVehicleWheelHit
                {
                    position = VehicleMath.ToAges(hit.point),
                    distance = hit.distance,
                    normal = VehicleMath.ToAges(hit.normal),
                    friction = surface.Friction,
                    flags = AgesVehicleH.AGES_VEHICLE_HIT,
                    surface = surface.Id,
                };
            }
            _hits[wheel] = found;
        }

        SurfaceInfo Describe(Collider collider)
        {
            var info = new SurfaceInfo { Body = collider.attachedRigidbody, Friction = defaultFriction };
            var surface = collider.GetComponentInParent<AgesVehicleSurface>();
            if (surface != null && surface.isActiveAndEnabled || surface != null && !Application.isPlaying)
            {
                info.Friction = surface.friction;
                info.Id = surface.surfaceId;
            }
            else if (collider.sharedMaterial != null) info.Friction = collider.sharedMaterial.dynamicFriction;
            return info;
        }

        void Apply(int n)
        {
            for (int i = 0; i < n; i++)
            {
                var v = _stepping[i];
                var rb = v.Body;
                var f = _forces[i];
                int first = (int)_firstWheel[i];
                for (int w = 0; w < v.Wheels.Count; w++) v.Wheels[w].Push(_wheelStates[first + w]);
                v.Stepped();
                if ((f.flags & AgesVehicleH.AGES_VEHICLE_FORCE_ASLEEP) != 0)
                {
                    if (!rb.IsSleeping()) rb.Sleep();
                    continue;
                }
                if ((f.flags & AgesVehicleH.AGES_VEHICLE_FORCE_WAKE) != 0) rb.WakeUp();
                var force = VehicleMath.ToVector(f.force);
                var torque = VehicleMath.ToVector(f.torque);
                var spin = VehicleMath.ToVector(f.angular_acceleration);
                if (force != Vector3.zero) rb.AddForce(force);
                if (torque != Vector3.zero) rb.AddTorque(torque);
                if (spin != Vector3.zero) rb.AddTorque(spin, ForceMode.Acceleration);
            }
        }

        void DrainEvents(SystemHandle<AgesVehicleApi> h)
        {
            AgesCore.Reserve(ref _events, 64);
            uint count;
            do
            {
                count = 0;
                int r = h.Api.events_drain(h.Context, NativeWorld, (AgesVehicleEvent*)_events.GetUnsafePtr(), (uint)_events.Length, &count);
                if (r < 0) break;
                for (int i = 0; i < count; i++)
                {
                    var e = _events[i];
                    if (_byUser.TryGetValue(e.user, out var v) && v != null)
                    {
                        try { v.Raise(e); }
                        catch (Exception exception) { Debug.LogException(exception, v); }
                    }
                }
            } while (count == _events.Length && _world != 0);
        }
    }
}
