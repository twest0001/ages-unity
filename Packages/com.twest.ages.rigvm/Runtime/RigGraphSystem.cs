// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;
using UnityEngine.Jobs;

namespace Ages.Rigvm
{
    /// <summary>
    /// One batch per frame for every RigGraph: read bone locals, evaluate in jobs,
    /// write them back. Runs in LateUpdate, after the Animator.
    /// Trace queries are not wired up yet.
    /// </summary>
    [DefaultExecutionOrder(1000)]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    sealed unsafe class RigGraphSystem : MonoBehaviour
    {
        static RigGraphSystem s_Instance;
        readonly List<RigGraph> _graphs = new List<RigGraph>();
        readonly List<int> _first = new List<int>();
        TransformAccessArray _bones;
        NativeArray<AgesTransform> _pose;
        NativeArray<AgesRigvmItem> _items;
        bool _dirty;

        public static void Add(RigGraph graph)
        {
            if (s_Instance == null)
            {
                var host = new GameObject("AGES Rig Graph System") { hideFlags = HideFlags.HideAndDontSave };
                s_Instance = host.AddComponent<RigGraphSystem>();
                if (Application.isPlaying) DontDestroyOnLoad(host);
            }
            s_Instance._graphs.Add(graph);
            s_Instance._dirty = true;
        }

        public static void Remove(RigGraph graph)
        {
            if (s_Instance == null) return;
            s_Instance._graphs.Remove(graph);
            s_Instance._dirty = true;
        }

        void Rebuild()
        {
            Release();
            var transforms = new List<Transform>();
            _first.Clear();
            foreach (var g in _graphs)
            {
                _first.Add(transforms.Count);
                transforms.AddRange(g.Bones);
            }
            _bones = new TransformAccessArray(transforms.ToArray());
            _pose = new NativeArray<AgesTransform>(transforms.Count, Allocator.Persistent);
            _items = new NativeArray<AgesRigvmItem>(_graphs.Count, Allocator.Persistent);
            _dirty = false;
        }

        void Release()
        {
            if (_bones.isCreated) _bones.Dispose();
            if (_pose.IsCreated) _pose.Dispose();
            if (_items.IsCreated) _items.Dispose();
        }

        void OnDestroy()
        {
            Release();
            if (s_Instance == this) s_Instance = null;
        }

        void LateUpdate()
        {
            if (_dirty) Rebuild();
            if (_graphs.Count == 0) return;
            var library = RigVmLibrary.Handle;
            library.Complete();

            var pose = (AgesTransform*)_pose.GetUnsafePtr();
            for (int i = 0; i < _graphs.Count; i++)
            {
                var g = _graphs[i];
                var root = g.transform;
                _items[i] = new AgesRigvmItem
                {
                    inst = g.Instance,
                    in_local = pose + _first[i],
                    out_local = pose + _first[i],
                    root_to_world = RigHierarchyAsset.ToAges(root.position, root.rotation, root.lossyScale),
                    time = Time.timeAsDouble,
                    delta_time = Time.deltaTime,
                    bone_count = (uint)g.Bones.Length,
                };
            }
            var frame = new AgesRigvmFrame
            {
                size = (uint)sizeof(AgesRigvmFrame),
                version = AgesRigvmH.AGES_RIGVM_FRAME_VERSION,
                item_count = (uint)_items.Length,
                items = (AgesRigvmItem*)_items.GetUnsafePtr(),
            };

            var read = new ReadJob { Pose = _pose }.ScheduleReadOnly(_bones, 64);
            read.Complete(); // frame_begin is a MAIN call on the filled items
            int begun = library.Api.frame_begin(library.Context, &frame);
            var evaluate = new EvaluateJob { Frame = frame }.Schedule(_items.Length, 1);
            var write = new WriteJob { Pose = _pose }.Schedule(_bones, evaluate);
            library.AddDependency(write);
            library.Complete(); // the frame struct lives on this stack
            library.Api.frame_end(library.Context, &frame);
            if (begun < 0) AgesHost.DrainLog();
        }

        [BurstCompile]
        struct ReadJob : IJobParallelForTransform
        {
            public NativeArray<AgesTransform> Pose;

            public void Execute(int index, TransformAccess t)
            {
                Vector3 p = t.localPosition, s = t.localScale;
                Quaternion q = t.localRotation;
                Pose[index] = new AgesTransform
                {
                    rot = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w },
                    pos = new AgesVec3 { x = p.x, y = p.y, z = p.z },
                    scale = new AgesVec3 { x = s.x, y = s.y, z = s.z },
                };
            }
        }

        [BurstCompile]
        struct EvaluateJob : IJobParallelFor
        {
            [NativeDisableUnsafePtrRestriction] public AgesRigvmFrame Frame;
            [Unity.Collections.LowLevel.Unsafe.NativeSetThreadIndex] int _thread;

            public void Execute(int index)
            {
                ref var slot = ref RigVmLibrary.Slot.Data;
                var frame = Frame;
                slot.api.evaluate_range(slot.ctx, &frame, (uint)index, (uint)index + 1, (uint)_thread);
            }
        }

        [BurstCompile]
        struct WriteJob : IJobParallelForTransform
        {
            [ReadOnly] public NativeArray<AgesTransform> Pose;

            public void Execute(int index, TransformAccess t)
            {
                var v = Pose[index];
                t.SetLocalPositionAndRotation(new Vector3(v.pos.x, v.pos.y, v.pos.z), new Quaternion(v.rot.x, v.rot.y, v.rot.z, v.rot.w));
                t.localScale = new Vector3(v.scale.x, v.scale.y, v.scale.z);
            }
        }
    }
}
