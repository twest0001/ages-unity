// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Jobs;
using Debug = UnityEngine.Debug;

namespace Ages.Cloth
{
    /// <summary>How a frame is stepped. Both give bit-identical results.</summary>
    public enum ClothSchedule
    {
        /// <summary>Burst jobs, one per cloth (step_range), then deform jobs; the main thread stays free.</summary>
        Jobs,
        /// <summary>The library's MAIN step, which fans out itself through the host's parallel_for.</summary>
        Step,
    }

    /// <summary>
    /// Runs the cloth frame for a set of AgesCloth components: Tick gathers bones and colliders
    /// and starts the step and deform work, Finish waits for it and uploads the vertices.
    /// AgesClothWorld drives one in play mode; the editor preview and validators drive their own.
    /// </summary>
    public sealed unsafe class ClothScheduler : IDisposable
    {
        public ClothSchedule schedule = ClothSchedule.Jobs;
        /// <summary>5.9 MaxPhysicsDeltaTime, seconds.</summary>
        public float maxDeltaTime = 1f / 30f;
        /// <summary>
        /// Longest time one step may simulate, seconds. The solver's substeps and iterations grow with the step time,
        /// so a slow frame would cost the cloth four times as much and slow the frame further; past this the cloth
        /// runs a little slower than real time instead.
        /// </summary>
        public float maxStepTime = 1f / 48f;
        /// <summary>
        /// Frames a cloth simulates after it appears (or teleports) before a stop limit may freeze it: a cloth that
        /// never stepped hangs in its rest pose and drops visibly into its drape the first time it is seen.
        /// </summary>
        public int settleFrames = 30;
        /// <summary>Record contacts and self-collision pairs for the debug lines (costs time).</summary>
        public bool recordDebug;

        readonly List<ClothBody> _bodies = new List<ClothBody>();
        readonly List<ClothBody> _active = new List<ClothBody>();
        readonly List<ClothBody> _raise = new List<ClothBody>();
        readonly ClothWorldColliders _worldQuery = new ClothWorldColliders();
        bool _dirty = true, _inFlight, _disposed;
        JobHandle _job;

        TransformAccessArray _transforms;
        NativeArray<int> _componentOf, _componentIndex, _status, _deformStatus, _run;
        int _runCount;
        NativeArray<int2> _bones;
        NativeArray<float4x4> _localToWorld, _worldToComponent;
        NativeArray<AgesTransform> _boneResults;
        NativeArray<AgesClothStepItem> _items;
        NativeArray<AgesClothStepResult> _results;
        NativeArray<AgesClothDeformItem> _deformItems;
        NativeArray<AgesClothCollider> _world;
        NativeArray<AgesClothCommand> _commands;
        NativeArray<ClothVertex> _vertices;
        NativeArray<AgesClothStepFrame> _stepFrame;
        NativeArray<AgesClothDeformFrame> _deformFrame;
        int _boneTotal, _vertexTotal, _worldTotal;

        /// <summary>Main-thread milliseconds of the last Tick and Finish.</summary>
        public double TickMilliseconds { get; private set; }
        public double FinishMilliseconds { get; private set; }
        public int ClothCount => _active.Count;
        /// <summary>Diagnostics: run step and deform serially on the main thread and time them (Step/Deform/Max, ms); Wait/Upload are timed in Finish.</summary>
        public bool profileSerial;
        /// <summary>Diagnostics and tests: step every cloth with no time, as an off-screen stop does.</summary>
        public bool stopAll;
        public double ProfIterations, ProfSubsteps;
        public double ProfStepMs, ProfStepMaxMs, ProfDeformMs, ProfWaitMs, ProfUploadMs;
        /// <summary>Cloths that are at rest and not being simulated this frame.</summary>
        public int SleepingCount { get; private set; }
        /// <summary>Frames a cloth must be calm for before it sleeps.</summary>
        public int sleepFrames = 60;
        /// <summary>Largest bounds change in meters per frame that still counts as calm.</summary>
        public float calmBounds = 0.0005f;
        public int VertexCount => _vertexTotal;

        public ClothScheduler()
        {
            ClothSystem.Releasing += ReleaseInstances;
#if UNITY_EDITOR
            s_Live.Add(this);
#endif
        }

#if UNITY_EDITOR
        // A domain reload never calls OnDestroy, so the owning world cannot free the
        // Persistent arrays itself: free every live scheduler before the reload. The list
        // must survive entering Play mode, or schedulers made before it are never freed.
        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
        static readonly List<ClothScheduler> s_Live = new List<ClothScheduler>();

        [UnityEditor.InitializeOnLoadMethod]
        static void HookReload() => UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += DisposeAll;

        static void DisposeAll()
        {
            foreach (var s in s_Live.ToArray()) s.Dispose();
            s_Live.Clear();
        }
#endif

        public void Add(AgesCloth cloth)
        {
            if (!cloth || cloth.Owner == this) return;
            cloth.Owner?.Remove(cloth);
            Finish();
            var body = new ClothBody(cloth);
            cloth.Owner = this;
            cloth.Body = body;
            _bodies.Add(body);
        }

        public void Remove(AgesCloth cloth)
        {
            if (!cloth || cloth.Owner != this) return;
            Finish();
            var body = cloth.Body;
            if (body != null)
            {
                body.Dispose();
                _bodies.Remove(body);
                _active.Remove(body);
                _dirty = true;
            }
            cloth.Body = null;
            cloth.Owner = null;
        }

        /// <summary>Starts one frame of every cloth.</summary>
        public void Tick(float deltaTime, float time)
        {
            if (_disposed) return;
            Finish();
            long start = Stopwatch.GetTimestamp();
            SyncBodies();
            if (_dirty) Layout();
            int n = _active.Count;
            if (n == 0) return;

            var system = ClothSystem.Handle;
            system.Complete();
            SendCommands(system);
            FillItems(deltaTime, time);
            _status[0] = 0;

            var gather = new ClothGatherJob
            {
                ComponentOf = _componentOf, LocalToWorld = _localToWorld, WorldToComponent = _worldToComponent,
            }.ScheduleReadOnly(_transforms, 32);
            var bones = new ClothBoneJob
            {
                Bones = _bones, LocalToWorld = _localToWorld, WorldToComponent = _worldToComponent, Result = _boneResults,
            }.Schedule(_boneTotal, 64, gather);
            var items = new ClothItemJob
            {
                ComponentIndex = _componentIndex, LocalToWorld = _localToWorld, Items = _items,
            }.Schedule(n, 16, gather);
            var ready = JobHandle.CombineDependencies(bones, items);

            var step = (AgesClothStepFrame*)_stepFrame.GetUnsafePtr();
            var deform = (AgesClothDeformFrame*)_deformFrame.GetUnsafePtr();
            FillFrames(step, deform);

            JobHandle stepped;
            if (schedule == ClothSchedule.Step)
            {
                ready.Complete();
                _status[0] = Math.Min(0, system.Api.step(system.Context, step));
                stepped = default;
                _job = new ClothDeformJob { Frame = deform, Status = _deformStatus, Run = _run }.Schedule(_runCount, 1, stepped);
            }
            else if (_runCount == 0)
                _job = ready;
            else if (profileSerial)
            {
                ready.Complete();
                ref var slot = ref ClothShared.Slot.Data;
                double sum = 0, max = 0;
                for (int k = 0; k < _runCount; k++)
                {
                    long t = Stopwatch.GetTimestamp(); int i = _run[k];
                    slot.api.step_range(slot.ctx, step, (uint)i, (uint)i + 1, 0);
                    double ms = Since(t); sum += ms; if (ms > max) max = ms;
                }
                ProfStepMs = sum; ProfStepMaxMs = max;
                long t1 = Stopwatch.GetTimestamp();
                for (int k = 0; k < _runCount; k++) { int i = _run[k]; _deformStatus[i] = slot.api.deform_range(slot.ctx, deform, (uint)i, (uint)i + 1, 0); }
                ProfDeformMs = Since(t1);
                _job = default;
            }
            else
            {
                stepped = new ClothStepJob { Frame = step, Status = _status, Run = _run }.Schedule(_runCount, 1, ready);
                _job = new ClothDeformJob { Frame = deform, Status = _deformStatus, Run = _run }.Schedule(_runCount, 1, stepped);
            }
            system.AddDependency(_job);
            _inFlight = true;
            JobHandle.ScheduleBatchedJobs();
            TickMilliseconds = Since(start);
        }

        /// <summary>Waits for the frame in flight and uploads its vertices. Safe to call twice.</summary>
        public void Finish()
        {
            if (!_inFlight) return;
            long start = Stopwatch.GetTimestamp();
            _job.Complete();
            _job = default;
            _inFlight = false;
            ProfWaitMs = Since(start);
            AgesHost.DrainLog();
            if (_status[0] < 0) Debug.LogWarning($"[ages] cloth step: {AgesCore.ResultName(_status[0])} ({_status[0]})");

            double iterSum = 0, subSum = 0; int ran = 0;
            for (int i = 0; i < _active.Count; i++)
            {
                var body = _active[i];
                if (body.Asleep) continue; // not stepped, deformed or uploaded: its mesh is as it was left
                var r = _results[i];
                iterSum += r.iterations_used; subSum += r.substeps_used; ran++;
                body.Report(r.result, "step");
                body.Report(_deformStatus[i], "deform");
                if (r.result >= 0 && body.Stepped && body.Cloth && (r.flags & AgesClothH.AGES_CLOTH_STATE_ENABLED) != 0)
                    body.AfterStep();   // pin forces and new tears; events wait until every body is done
                if (r.result < 0 || body.Render == null || !body.Cloth) continue;
                // A disabled instance is not stepped: its result is empty and the old bounds hold.
                if ((r.flags & AgesClothH.AGES_CLOTH_STATE_ENABLED) != 0)
                {
                    body.LastFlags = r.flags;
                    var bounds = new Bounds();
                    bounds.SetMinMax(new Vector3(r.bounds_min.x, r.bounds_min.y, r.bounds_min.z),
                        new Vector3(r.bounds_max.x, r.bounds_max.y, r.bounds_max.z));
                    UpdateCalm(body, r.flags, bounds);
                    body.WorldBounds = bounds;
                    body.Render.Mesh.bounds = ToLocal(body.Component.worldToLocalMatrix, bounds);
                }
                if (_deformStatus[i] >= 0) body.Render.Upload(_vertices, body.VertexOffset);
            }
            // Handlers may add or remove pins and cloths, so they run after the loop.
            _raise.Clear();
            _raise.AddRange(_active);
            for (int i = 0; i < _raise.Count; i++)
                if (_raise[i].Cloth) _raise[i].RaiseEvents();
            _raise.Clear();
            FinishMilliseconds = Since(start);
            ProfUploadMs = FinishMilliseconds - ProfWaitMs;
            ProfIterations = ran > 0 ? iterSum / ran : 0; ProfSubsteps = ran > 0 ? subSum / ran : 0;
        }

        // A cloth that stays within calmBounds for sleepFrames simulated frames, with nothing teleporting or resetting it, goes to sleep.
        void UpdateCalm(ClothBody body, uint flags, Bounds bounds)
        {
            if (!body.Stepped) return;
            const uint unsettled = AgesClothH.AGES_CLOTH_STATE_TELEPORTED | AgesClothH.AGES_CLOTH_STATE_RESET;
            var previous = body.WorldBounds;
            bool calm = (flags & unsettled) == 0
                && (bounds.min - previous.min).sqrMagnitude < calmBounds * calmBounds
                && (bounds.max - previous.max).sqrMagnitude < calmBounds * calmBounds;
            body.CalmFrames = calm ? body.CalmFrames + 1 : 0;
            if (!calm || body.CalmFrames < sleepFrames || !body.Cloth.allowSleep || schedule != ClothSchedule.Jobs) return;
            body.Asleep = true;
            body.SleepHash = body.InputHash();
            body.SleepWind = body.LastWind;
        }

        static double Since(long start) => (Stopwatch.GetTimestamp() - start) * 1000.0 / Stopwatch.Frequency;

        static Bounds ToLocal(Matrix4x4 m, Bounds world)
        {
            var e = world.extents;
            var extents = new Vector3(
                Mathf.Abs(m.m00) * e.x + Mathf.Abs(m.m01) * e.y + Mathf.Abs(m.m02) * e.z,
                Mathf.Abs(m.m10) * e.x + Mathf.Abs(m.m11) * e.y + Mathf.Abs(m.m12) * e.z,
                Mathf.Abs(m.m20) * e.x + Mathf.Abs(m.m21) * e.y + Mathf.Abs(m.m22) * e.z);
            return new Bounds(m.MultiplyPoint3x4(world.center), extents * 2);
        }

        void SyncBodies()
        {
            if (_bodies.Count == 0) return;
            ClothSystem.Handle.Complete();
            for (int i = 0; i < _bodies.Count; i++)
            {
                var body = _bodies[i];
                if (!body.NeedsRebuild()) continue;
                body.Create();
                _dirty = true;
            }
        }

        /// <summary>Rebuilds the shared arrays after cloths come, go or change.</summary>
        void Layout()
        {
            _dirty = false;
            _active.Clear();
            foreach (var b in _bodies)
                if (b.Created)
                    _active.Add(b);

            int n = _active.Count, transforms = 0, worlds = 0;
            _boneTotal = 0;
            _vertexTotal = 0;
            foreach (var b in _active) transforms += 1 + b.Skeleton.Count;
            if (_transforms.isCreated) _transforms.Dispose();
            if (n == 0) return;

            var list = new Transform[transforms];
            AgesCore.Reserve(ref _componentOf, transforms);
            AgesCore.Reserve(ref _localToWorld, transforms);
            AgesCore.Reserve(ref _worldToComponent, n);
            AgesCore.Reserve(ref _componentIndex, n);
            AgesCore.Reserve(ref _bones, transforms - n);
            AgesCore.Reserve(ref _boneResults, transforms - n);
            int at = 0;
            for (int i = 0; i < n; i++)
            {
                var b = _active[i];
                _componentIndex[i] = at;
                _componentOf[at] = i;
                list[at++] = b.Component;
                b.BoneOffset = _boneTotal;
                foreach (var t in b.Skeleton)
                {
                    _bones[_boneTotal++] = new int2(i, at);
                    _componentOf[at] = -1;
                    list[at++] = t;
                }
                b.VertexOffset = _vertexTotal;
                _vertexTotal += b.Render.VertexCount;
                b.WorldSlot = b.WorldCollision ? worlds++ : -1;
            }
            _transforms = new TransformAccessArray(list);

            _worldTotal = worlds * (int)AgesClothH.AGES_CLOTH_MAX_WORLD_COLLIDERS;
            AgesCore.Reserve(ref _items, n);
            AgesCore.Reserve(ref _deformStatus, n);
            AgesCore.Reserve(ref _run, n);
            AgesCore.Reserve(ref _results, n);
            AgesCore.Reserve(ref _deformItems, n);
            AgesCore.Reserve(ref _commands, n * ClothBody.MaxCommands);
            AgesCore.Reserve(ref _world, _worldTotal);
            AgesCore.Reserve(ref _vertices, _vertexTotal);
            if (!_status.IsCreated) _status = new NativeArray<int>(1, Allocator.Persistent);
            if (!_stepFrame.IsCreated) _stepFrame = new NativeArray<AgesClothStepFrame>(1, Allocator.Persistent);
            if (!_deformFrame.IsCreated) _deformFrame = new NativeArray<AgesClothDeformFrame>(1, Allocator.Persistent);
            // Rest data: what a binding without tangents leaves untouched.
            foreach (var b in _active)
            {
                var data = b.Cloth.asset.render;
                for (int v = 0; v < b.Render.VertexCount; v++) _vertices[b.VertexOffset + v] = ClothRenderCopy.Rest(data, v);
            }
        }

        void SendCommands(SystemHandle<AgesClothApi> system)
        {
            var commands = (AgesClothCommand*)_commands.GetUnsafePtr();
            int count = 0;
            for (int i = 0; i < _active.Count; i++) count += _active[i].Update(commands + count);
            if (count == 0) return;
            int r = system.Api.instances_command(system.Context, commands, (uint)count);
            if (r < 0) Debug.LogWarning($"[ages] cloth instances_command: {AgesCore.ResultName(r)} ({r})");
        }

        void FillItems(float deltaTime, float time)
        {
            var gravity = Physics.gravity;
            var physics = Physics.defaultPhysicsScene;
            bool lod = Application.isPlaying && GatherCameras();
            int frame = Time.frameCount;
            _runCount = 0;
            int sleeping = 0;
            for (int i = 0; i < _active.Count; i++)
            {
                var body = _active[i];
                var cloth = body.Cloth;
                bool skip = false;
                float dt = deltaTime;
                var wind = AgesClothWind.Sample(body.WorldBounds.center, time);
                body.LastWind = wind;
                body.Stepped = false;
                if (body.Asleep)
                {
                    bool disturbed = body.Disturbed || cloth.PendingStepFlags != 0 || !cloth.allowSleep || !cloth.simulate
                        || (wind - body.SleepWind).sqrMagnitude > cloth.sleepWindSpeed * cloth.sleepWindSpeed + 1e-8f || body.InputHash() != body.SleepHash;
                    if (!disturbed) { sleeping++; _results[i] = default; continue; }
                    body.Asleep = false;
                    body.CalmFrames = 0;
                }
                body.Disturbed = false;
                if (lod && (cloth.halfRateDistance > 0 || cloth.stopDistance > 0))
                {
                    float distance = NearestCamera(body.WorldBounds);
                    if (cloth.stopDistance > 0 && distance > cloth.stopDistance && body.SimulatedFrames >= settleFrames) skip = true;
                    else if (cloth.halfRateDistance > 0 && distance > cloth.halfRateDistance && ((frame + i) & 1) != 0) skip = true;
                    // The time of skipped frames joins the next step, but never past the solver's time cap: a longer step teleports.
                    if (skip) body.SkippedTime = Mathf.Min(body.SkippedTime + deltaTime, maxDeltaTime);
                    else { dt = Mathf.Max(deltaTime, Mathf.Min(deltaTime + body.SkippedTime, maxDeltaTime)); body.SkippedTime = 0; }
                }
                dt = Mathf.Min(dt, maxStepTime);
                var item = new AgesClothStepItem
                {
                    instance = body.Handle,
                    gravity = ClothCook.Vec(gravity),
                    dt = dt,
                    wind_velocity = ClothCook.Vec(wind),
                    flags = cloth.PendingStepFlags,
                    bone_offset = (uint)body.BoneOffset,
                    velocity_scale = cloth.velocityScale,
                };
                cloth.PendingStepFlags = 0;
                if ((item.flags & (AgesClothH.AGES_CLOTH_STEP_TELEPORT | AgesClothH.AGES_CLOTH_STEP_TELEPORT_RESET)) != 0) body.SimulatedFrames = 0;
                if (skip || stopAll || (!cloth.updateWhenOffscreen && Application.isPlaying && body.SimulatedFrames >= settleFrames && !body.Render.Renderer.isVisible))
                    item.flags |= AgesClothH.AGES_CLOTH_STEP_NO_SIMULATE;
                if (body.WorldSlot >= 0)
                {
                    int offset = body.WorldSlot * (int)AgesClothH.AGES_CLOTH_MAX_WORLD_COLLIDERS;
                    var query = body.WorldBounds;
                    query.Expand(cloth.worldQueryPadding * 2);
                    item.world_collider_offset = (uint)offset;
                    item.world_collider_count = (uint)_worldQuery.Gather(physics, query, cloth.worldCollision,
                        body.CharacterRoot, _world, offset);
                }
                body.Stepped = (item.flags & AgesClothH.AGES_CLOTH_STEP_NO_SIMULATE) == 0;
                if (body.Stepped) body.SimulatedFrames++;
                _items[i] = item;
                _results[i] = default;
                _run[_runCount++] = i;
                _deformItems[i] = new AgesClothDeformItem
                {
                    instance = body.Handle,
                    binding_id = body.BindingId,
                    vertex_offset = (uint)body.VertexOffset,
                    bone_offset = (uint)body.BoneOffset,
                    space = AgesClothH.AGES_CLOTH_SPACE_COMPONENT,
                };
            }
            SleepingCount = sleeping;
        }

        readonly List<Vector3> _cameraPositions = new List<Vector3>();

        // The positions of the cameras that render the game (the nearest one decides a cloth's update rate).
        bool GatherCameras()
        {
            _cameraPositions.Clear();
            foreach (var camera in Camera.allCameras)
                if (camera.enabled && camera.cameraType == CameraType.Game) _cameraPositions.Add(camera.transform.position);
            return _cameraPositions.Count > 0;
        }

        float NearestCamera(Bounds bounds)
        {
            float best = float.MaxValue;
            foreach (var p in _cameraPositions) best = Mathf.Min(best, Mathf.Sqrt(bounds.SqrDistance(p)));
            return best;
        }

        void FillFrames(AgesClothStepFrame* step, AgesClothDeformFrame* deform)
        {
            // The bone and item jobs are already scheduled and write these arrays; only jobs that depend on them use the
            // pointers, so they are taken without the safety check (a checked pointer throws here in the editor).
            var bones = (AgesTransform*)NativeArrayUnsafeUtility.GetUnsafeBufferPointerWithoutChecks(_boneResults);
            *step = new AgesClothStepFrame
            {
                size = (uint)sizeof(AgesClothStepFrame),
                version = AgesClothH.AGES_CLOTH_DESC_VERSION,
                items = (AgesClothStepItem*)NativeArrayUnsafeUtility.GetUnsafeBufferPointerWithoutChecks(_items),
                item_count = (uint)_active.Count,
                flags = recordDebug ? AgesClothH.AGES_CLOTH_FRAME_RECORD_DEBUG : 0u,
                bones = bones,
                bone_total = (ulong)_boneTotal,
                world_colliders = _worldTotal > 0 ? (AgesClothCollider*)_world.GetUnsafePtr() : null,
                world_collider_total = (ulong)_worldTotal,
                results = (AgesClothStepResult*)_results.GetUnsafePtr(),
                max_dt = maxDeltaTime,
            };
            var vertices = (byte*)_vertices.GetUnsafePtr();
            uint stride = (uint)sizeof(ClothVertex);
            *deform = new AgesClothDeformFrame
            {
                size = (uint)sizeof(AgesClothDeformFrame),
                version = AgesClothH.AGES_CLOTH_DESC_VERSION,
                items = (AgesClothDeformItem*)_deformItems.GetUnsafePtr(),
                item_count = (uint)_active.Count,
                bones = bones,
                bone_total = (ulong)_boneTotal,
                positions = new AgesView { data = vertices, count = (ulong)_vertexTotal, stride = stride },
                normals = new AgesView { data = vertices + 12, count = (ulong)_vertexTotal, stride = stride },
                tangents = new AgesView { data = vertices + 24, count = (ulong)_vertexTotal, stride = stride },
            };
        }

        void ReleaseInstances()
        {
            Finish();
            foreach (var b in _bodies) b.Dispose();
            _active.Clear();
            _dirty = true;
        }

        public void Dispose()
        {
            if (_disposed) return;
            Finish();
            _disposed = true;
#if UNITY_EDITOR
            s_Live.Remove(this);
#endif
            ClothSystem.Releasing -= ReleaseInstances;
            foreach (var b in _bodies)
            {
                b.Dispose();
                if (b.Cloth)
                {
                    b.Cloth.Body = null;
                    b.Cloth.Owner = null;
                }
            }
            _bodies.Clear();
            _active.Clear();
            _worldQuery.Dispose();
            if (_transforms.isCreated) _transforms.Dispose();
            Free(ref _componentOf);
            Free(ref _componentIndex);
            Free(ref _status);
            Free(ref _deformStatus);
            Free(ref _run);
            Free(ref _bones);
            Free(ref _localToWorld);
            Free(ref _worldToComponent);
            Free(ref _boneResults);
            Free(ref _items);
            Free(ref _results);
            Free(ref _deformItems);
            Free(ref _world);
            Free(ref _commands);
            Free(ref _vertices);
            Free(ref _stepFrame);
            Free(ref _deformFrame);
        }

        static void Free<T>(ref NativeArray<T> a) where T : unmanaged
        {
            if (a.IsCreated) a.Dispose();
            a = default;
        }
    }
}
