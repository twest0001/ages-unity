// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Flesh
{
    /// <summary>
    /// Runs the flesh frame for a set of bodies: gathers bones, colliders and activations,
    /// steps and deforms in Burst jobs, uploads the vertices. FleshWorld drives one in play
    /// mode; editor previews and validators drive their own. No managed allocation per frame.
    /// </summary>
    public sealed unsafe class FleshScheduler : IDisposable
    {
        /// <summary>Longest step, seconds.</summary>
        public float maxDeltaTime = 1f / 30f;

        readonly List<FleshBody> _bodies = new List<FleshBody>();
        readonly List<FleshBody> _active = new List<FleshBody>();
        bool _dirty = true;

        NativeArray<AgesFleshStepItem> _items;
        NativeArray<AgesFleshStepResult> _results;
        NativeArray<AgesTransform> _bones;
        NativeArray<AgesFleshCollider> _colliders;
        NativeArray<float> _activations;
        NativeArray<AgesFleshDeformItem> _deformItems;
        NativeArray<FleshVertex> _vertices;
        NativeArray<int> _status, _deformStatus;
        NativeArray<AgesFleshStepFrame> _stepFrame;
        NativeArray<AgesFleshDeformFrame> _deformFrame;
        NativeArray<AgesFleshCommand> _commands;
        int _boneTotal, _vertexTotal, _activationTotal, _colliderTotal;

        public FleshScheduler() => FleshSystem.Releasing += ReleaseInstances;

        public void Add(FleshBody body)
        {
            if (body && !_bodies.Contains(body)) _bodies.Add(body);
        }

        public void Remove(FleshBody body)
        {
            if (!_bodies.Remove(body)) return;
            body.Release();
            _active.Remove(body);
            _dirty = true;
        }

        /// <summary>One frame of every body, finished before it returns.</summary>
        public void Step(float deltaTime)
        {
            SyncBodies();
            if (_dirty || ColliderCountsChanged()) Layout();
            int n = _active.Count;
            if (n == 0) return;

            var system = FleshSystem.Handle;
            system.Complete();
            SendCommands(system);
            Gather(deltaTime);

            var step = (AgesFleshStepFrame*)_stepFrame.GetUnsafePtr();
            var deform = (AgesFleshDeformFrame*)_deformFrame.GetUnsafePtr();
            FillFrames(step, deform);
            _status[0] = 0;
            var stepped = new FleshStepJob { Frame = step, Status = _status }.Schedule(n, 1);
            var job = new FleshDeformJob { Frame = deform, Status = _deformStatus }.Schedule(n, 1, stepped);
            system.AddDependency(job);
            job.Complete();
            Apply();
        }

        void SyncBodies()
        {
            for (int i = 0; i < _bodies.Count; i++)
            {
                var body = _bodies[i];
                if (!body.NeedsRebuild()) continue;
                body.Create();
                _dirty = true;
            }
        }

        bool ColliderCountsChanged()
        {
            for (int i = 0; i < _active.Count; i++)
                if (CountColliders(_active[i]) != _active[i].ColliderCount)
                    return true;
            return false;
        }

        static int CountColliders(FleshBody b)
        {
            int n = 0;
            for (int i = 0; i < b.colliders.Count; i++)
                if (b.colliders[i] && b.colliders[i].isActiveAndEnabled)
                    n++;
            return Math.Min(n, (int)AgesFleshH.AGES_FLESH_MAX_COLLIDERS);
        }

        void Layout()
        {
            _dirty = false;
            _active.Clear();
            _boneTotal = _vertexTotal = _activationTotal = _colliderTotal = 0;
            foreach (var b in _bodies)
            {
                if (!b.Created) continue;
                b.BoneOffset = _boneTotal;
                b.VertexOffset = _vertexTotal;
                b.ActivationOffset = _activationTotal;
                b.ColliderOffset = _colliderTotal;
                b.ColliderCount = CountColliders(b);
                _boneTotal += b.Bones.Length;
                _vertexTotal += b.Render.VertexCount;
                _activationTotal += b.asset.muscles.Count;
                _colliderTotal += b.ColliderCount;
                _active.Add(b);
            }
            int n = _active.Count;
            if (n == 0) return;
            AgesCore.Reserve(ref _items, n);
            AgesCore.Reserve(ref _results, n);
            AgesCore.Reserve(ref _deformItems, n);
            AgesCore.Reserve(ref _deformStatus, n);
            AgesCore.Reserve(ref _commands, n * 2);
            AgesCore.Reserve(ref _bones, _boneTotal);
            AgesCore.Reserve(ref _colliders, _colliderTotal);
            AgesCore.Reserve(ref _activations, _activationTotal);
            AgesCore.Reserve(ref _vertices, _vertexTotal);
            if (!_status.IsCreated) _status = new NativeArray<int>(1, Allocator.Persistent);
            if (!_stepFrame.IsCreated) _stepFrame = new NativeArray<AgesFleshStepFrame>(1, Allocator.Persistent);
            if (!_deformFrame.IsCreated) _deformFrame = new NativeArray<AgesFleshDeformFrame>(1, Allocator.Persistent);
            foreach (var b in _active)
                NativeArray<FleshVertex>.Copy(b.Render.Rest, 0, _vertices, b.VertexOffset, b.Render.VertexCount);
        }

        void SendCommands(SystemHandle<AgesFleshApi> system)
        {
            var commands = (AgesFleshCommand*)_commands.GetUnsafePtr();
            int count = 0;
            foreach (var b in _active)
            {
                int signature = b.ParamsSignature();
                if (signature != b.ParamsHash)
                {
                    b.ParamsHash = signature;
                    var p = b.BuildParams();
                    Report(b, system.Api.instance_set_params(system.Context, b.Handle, &p), "instance_set_params");
                }
                if (b.simulate != b.Simulating)
                {
                    b.Simulating = b.simulate;
                    commands[count++] = new AgesFleshCommand
                    {
                        instance = b.Handle,
                        type = b.simulate ? AgesFleshH.AGES_FLESH_CMD_ENABLE : AgesFleshH.AGES_FLESH_CMD_DISABLE,
                    };
                }
                if (b.PendingReset)
                {
                    b.PendingReset = false;
                    commands[count++] = new AgesFleshCommand { instance = b.Handle, type = AgesFleshH.AGES_FLESH_CMD_RESET };
                }
            }
            if (count == 0) return;
            int r = system.Api.instances_command(system.Context, commands, (uint)count);
            if (r < 0) Debug.LogWarning($"[ages] flesh instances_command: {AgesCore.ResultName(r)} ({r})");
        }

        void Gather(float deltaTime)
        {
            var gravity = FleshCook.Vec(Physics.gravity);
            for (int i = 0; i < _active.Count; i++)
            {
                var b = _active[i];
                var component = b.transform;
                var toComponent = component.worldToLocalMatrix;
                for (int k = 0; k < b.Bones.Length; k++)
                    _bones[b.BoneOffset + k] = b.Bones[k]
                        ? Decompose(toComponent * b.Bones[k].localToWorldMatrix)
                        : Decompose(Matrix4x4.identity);

                int at = b.ColliderOffset;
                for (int k = 0; k < b.colliders.Count && at < b.ColliderOffset + b.ColliderCount; k++)
                    if (b.colliders[k] && b.colliders[k].isActiveAndEnabled)
                        _colliders[at++] = b.colliders[k].ToNative();

                int muscles = b.asset.muscles.Count;
                for (int k = 0; k < muscles; k++)
                    _activations[b.ActivationOffset + k] =
                        b.lengthBasedActivation ? -1f : k < b.activations.Length ? b.activations[k] : 0;

                var world = Decompose(component.localToWorldMatrix);
                float s = Mathf.Max(Mathf.Abs(world.scale.x), Mathf.Max(Mathf.Abs(world.scale.y), Mathf.Abs(world.scale.z)));
                world.scale = new AgesVec3 { x = s, y = s, z = s };
                _items[i] = new AgesFleshStepItem
                {
                    instance = b.Handle,
                    component_to_world = world,
                    gravity = gravity,
                    dt = deltaTime,
                    bone_offset = (uint)b.BoneOffset,
                    collider_offset = (uint)b.ColliderOffset,
                    collider_count = (uint)b.ColliderCount,
                    velocity_scale = b.velocityScale,
                    activation_offset = (uint)b.ActivationOffset,
                    activation_count = (uint)muscles,
                };
                _results[i] = default;
                _deformItems[i] = new AgesFleshDeformItem
                {
                    instance = b.Handle,
                    binding_id = b.BindingId,
                    vertex_offset = (uint)b.VertexOffset,
                    space = AgesFleshH.AGES_FLESH_SPACE_COMPONENT,
                };
            }
        }

        static AgesTransform Decompose(Matrix4x4 m)
        {
            Vector3 x = m.GetColumn(0), y = m.GetColumn(1), z = m.GetColumn(2);
            var s = new Vector3(x.magnitude, y.magnitude, z.magnitude);
            if (Vector3.Dot(Vector3.Cross(x, y), z) < 0) s.x = -s.x;
            var q = s.z != 0 && s.y != 0 ? Quaternion.LookRotation(z / s.z, y / s.y) : Quaternion.identity;
            return new AgesTransform
            {
                rot = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w },
                pos = FleshCook.Vec(m.GetColumn(3)),
                scale = FleshCook.Vec(s),
            };
        }

        void FillFrames(AgesFleshStepFrame* step, AgesFleshDeformFrame* deform)
        {
            *step = new AgesFleshStepFrame
            {
                size = (uint)sizeof(AgesFleshStepFrame),
                version = AgesFleshH.AGES_FLESH_DESC_VERSION,
                items = (AgesFleshStepItem*)_items.GetUnsafePtr(),
                item_count = (uint)_active.Count,
                bones = (AgesTransform*)_bones.GetUnsafePtr(),
                bone_total = (ulong)_boneTotal,
                colliders = _colliderTotal > 0 ? (AgesFleshCollider*)_colliders.GetUnsafePtr() : null,
                collider_total = (ulong)_colliderTotal,
                activations = _activationTotal > 0 ? (float*)_activations.GetUnsafePtr() : null,
                activation_total = (ulong)_activationTotal,
                results = (AgesFleshStepResult*)_results.GetUnsafePtr(),
                max_dt = maxDeltaTime,
            };
            var v = (byte*)_vertices.GetUnsafePtr();
            uint stride = (uint)sizeof(FleshVertex);
            *deform = new AgesFleshDeformFrame
            {
                size = (uint)sizeof(AgesFleshDeformFrame),
                version = AgesFleshH.AGES_FLESH_DESC_VERSION,
                items = (AgesFleshDeformItem*)_deformItems.GetUnsafePtr(),
                item_count = (uint)_active.Count,
                positions = new AgesView { data = v, count = (ulong)_vertexTotal, stride = stride },
                normals = new AgesView { data = v + 12, count = (ulong)_vertexTotal, stride = stride },
                tangents = new AgesView { data = v + 24, count = (ulong)_vertexTotal, stride = stride },
            };
        }

        void Apply()
        {
            AgesHost.DrainLog();
            if (_status[0] < 0) Debug.LogWarning($"[ages] flesh step: {AgesCore.ResultName(_status[0])} ({_status[0]})");
            for (int i = 0; i < _active.Count; i++)
            {
                var b = _active[i];
                var r = _results[i];
                Report(b, r.result, "step");
                Report(b, _deformStatus[i], "deform");
                if (r.result < 0 || _deformStatus[i] < 0 || (r.flags & AgesFleshH.AGES_FLESH_STATE_ENABLED) == 0) continue;
                b.Render.Upload(_vertices, b.VertexOffset);
                b.Render.Mesh.bounds = ToLocal(b.transform.worldToLocalMatrix,
                    new Vector3(r.bounds_min.x, r.bounds_min.y, r.bounds_min.z),
                    new Vector3(r.bounds_max.x, r.bounds_max.y, r.bounds_max.z));
            }
        }

        static Bounds ToLocal(Matrix4x4 m, Vector3 min, Vector3 max)
        {
            Vector3 c = (min + max) * 0.5f, e = (max - min) * 0.5f;
            var extents = new Vector3(
                Mathf.Abs(m.m00) * e.x + Mathf.Abs(m.m01) * e.y + Mathf.Abs(m.m02) * e.z,
                Mathf.Abs(m.m10) * e.x + Mathf.Abs(m.m11) * e.y + Mathf.Abs(m.m12) * e.z,
                Mathf.Abs(m.m20) * e.x + Mathf.Abs(m.m21) * e.y + Mathf.Abs(m.m22) * e.z);
            return new Bounds(m.MultiplyPoint3x4(c), extents * 2);
        }

        static void Report(FleshBody body, int result, string what)
        {
            if (result >= 0 || body.Error != null) return;
            body.Error = $"flesh {what} failed: {AgesCore.ResultName(result)} ({result})";
            Debug.LogWarning("[ages] " + body.Error, body);
        }

        void ReleaseInstances()
        {
            foreach (var b in _bodies) b.Release();
            _active.Clear();
            _dirty = true;
        }

        public void Dispose()
        {
            FleshSystem.Releasing -= ReleaseInstances;
            ReleaseInstances();
            _bodies.Clear();
            Free(ref _items);
            Free(ref _results);
            Free(ref _bones);
            Free(ref _colliders);
            Free(ref _activations);
            Free(ref _deformItems);
            Free(ref _vertices);
            Free(ref _status);
            Free(ref _deformStatus);
            Free(ref _stepFrame);
            Free(ref _deformFrame);
            Free(ref _commands);
        }

        static void Free<T>(ref NativeArray<T> a) where T : unmanaged
        {
            if (a.IsCreated) a.Dispose();
            a = default;
        }
    }

    /// <summary>The play-mode driver, made on first use. Steps after animation, in LateUpdate.</summary>
    [DefaultExecutionOrder(1000)]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // s_World is checked for destruction
    [AddComponentMenu("")]
    [UnityEngine.Icon("Packages/com.twest.ages.flesh/Editor/Icons/AgesFleshWorld.png")]
    public sealed class FleshWorld : MonoBehaviour
    {
        static FleshWorld s_World;
        FleshScheduler _scheduler;

        internal static void Add(FleshBody body)
        {
            if (!Application.isPlaying) return;
            if (!s_World)
            {
                var go = new GameObject("AGES Flesh World") { hideFlags = HideFlags.HideAndDontSave };
                DontDestroyOnLoad(go);
                s_World = go.AddComponent<FleshWorld>();
            }
            s_World.Scheduler.Add(body);
        }

        internal static void Remove(FleshBody body)
        {
            if (s_World) s_World._scheduler?.Remove(body);
            else body.Release();
        }

        FleshScheduler Scheduler => _scheduler ?? (_scheduler = new FleshScheduler());

        void LateUpdate()
        {
            if (Time.deltaTime > 0) _scheduler?.Step(Time.deltaTime);
        }

        void OnDestroy()
        {
            _scheduler?.Dispose();
            _scheduler = null;
        }
    }
}
