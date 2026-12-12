// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Jobs;

namespace Ages.Facerig
{
    /// <summary>
    /// Evaluates every enabled face after animation: one job over evaluate_range, one
    /// over the bone transforms, then blend shapes and material properties.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class FaceRigSystem
    {
        static readonly List<AgesFaceRig> s_Faces = new List<AgesFaceRig>();
        static readonly List<AgesFaceRig> s_Ready = new List<AgesFaceRig>();
        static FaceRigTicker s_Ticker;
        static TransformAccessArray s_Transforms;
        static NativeArray<int> s_Source;
        static NativeArray<float3> s_Position, s_Scale;
        static NativeArray<quaternion> s_Rotation;
        static ulong s_Signature;

        public static int FaceCount => s_Faces.Count;
        public static double LastMilliseconds { get; private set; }

        internal static void Add(AgesFaceRig face)
        {
            if (!s_Faces.Contains(face)) s_Faces.Add(face);
            if (s_Ticker != null) return;
            // The ticker object survives a script reload; the static does not.
            s_Ticker = UnityEngine.Object.FindAnyObjectByType<FaceRigTicker>();
            if (s_Ticker != null) return;
            var go = new GameObject("AGES Face Rig System") { hideFlags = HideFlags.HideInHierarchy };
            UnityEngine.Object.DontDestroyOnLoad(go);
            s_Ticker = go.AddComponent<FaceRigTicker>();
        }

        internal static void Remove(AgesFaceRig face)
        {
            if (s_Faces.Remove(face)) s_Signature = 0;
        }

        /// <summary>Rebuild the transform bindings on the next frame (after AutoBind or a mode change).</summary>
        public static void Invalidate() => s_Signature = 0;

        [BurstCompile]
        struct EvaluateJob : IJobParallelFor
        {
            [NativeDisableUnsafePtrRestriction] public AgesFacerigFrame* Frame;

            public void Execute(int index)
            {
                ref var slot = ref AgesFacerigSlot.Slot.Data;
                slot.api.evaluate_range(slot.ctx, Frame, (uint)index, (uint)index + 1, 0);
            }
        }

        [BurstCompile]
        struct TransformJob : IJobParallelForTransform
        {
            [ReadOnly] public NativeArray<AgesTransform> Deltas;
            [ReadOnly] public NativeArray<int> Source;
            [ReadOnly] public NativeArray<float3> Position, Scale;
            [ReadOnly] public NativeArray<quaternion> Rotation;

            public void Execute(int index, TransformAccess transform)
            {
                if (!transform.isValid) return;
                var d = Deltas[Source[index]];
                var q = new float4(d.rot.x, d.rot.y, d.rot.z, d.rot.w);
                if (math.lengthsq(q) == 0f) return; // this face was not evaluated
                float3 p = Position[index] + new float3(d.pos.x, d.pos.y, d.pos.z);
                quaternion r = math.mul(Rotation[index], new quaternion(q));
                transform.SetLocalPositionAndRotation(p, r);
                transform.localScale = Scale[index] + new float3(d.scale.x, d.scale.y, d.scale.z);
            }
        }

        // The frame arrays of one batch.
        struct Batch : IDisposable
        {
            public NativeArray<AgesFacerigFrame> Frame;
            public NativeArray<AgesFacerigInstance> Instances;
            public NativeArray<uint> JointOffsets, BlendOffsets, MapOffsets;
            public NativeArray<AgesTransform> Joints;
            public NativeArray<float> Blends, Maps;
            public NativeArray<int> Results;

            public Batch(List<AgesFaceRig> faces, Allocator allocator)
            {
                int n = faces.Count;
                Instances = new NativeArray<AgesFacerigInstance>(n, allocator);
                JointOffsets = new NativeArray<uint>(n, allocator);
                BlendOffsets = new NativeArray<uint>(n, allocator);
                MapOffsets = new NativeArray<uint>(n, allocator);
                Results = new NativeArray<int>(n, allocator);
                uint joints = 0, blends = 0, maps = 0;
                for (int i = 0; i < n; i++)
                {
                    var face = faces[i];
                    Instances[i] = face.Instance;
                    JointOffsets[i] = joints;
                    BlendOffsets[i] = blends;
                    MapOffsets[i] = maps;
                    joints += face.Info.joint_count;
                    blends += face.Info.blend_shape_count;
                    maps += face.Info.anim_map_count;
                }
                Joints = new NativeArray<AgesTransform>((int)joints, allocator);
                Blends = new NativeArray<float>((int)blends, allocator);
                Maps = new NativeArray<float>((int)maps, allocator);
                Frame = new NativeArray<AgesFacerigFrame>(1, allocator);
                Frame[0] = new AgesFacerigFrame
                {
                    size = (uint)sizeof(AgesFacerigFrame),
                    version = AgesFacerigH.AGES_FACERIG_FRAME_VERSION,
                    instance_count = (uint)n,
                    instances = (AgesFacerigInstance*)Instances.GetUnsafePtr(),
                    joints = (AgesTransform*)Joints.GetUnsafePtr(),
                    joint_offsets = (uint*)JointOffsets.GetUnsafePtr(),
                    blend_weights = (float*)Blends.GetUnsafePtr(),
                    blend_offsets = (uint*)BlendOffsets.GetUnsafePtr(),
                    map_weights = (float*)Maps.GetUnsafePtr(),
                    map_offsets = (uint*)MapOffsets.GetUnsafePtr(),
                    results = (int*)Results.GetUnsafePtr(),
                };
            }

            public AgesFacerigFrame* Pointer => (AgesFacerigFrame*)Frame.GetUnsafePtr();

            public void ApplyWeights(List<AgesFaceRig> faces)
            {
                var blends = (float*)Blends.GetUnsafePtr();
                var maps = (float*)Maps.GetUnsafePtr();
                for (int i = 0; i < faces.Count; i++)
                    if (Results[i] >= 0) faces[i].ApplyWeights(blends + BlendOffsets[i], maps + MapOffsets[i]);
            }

            public void Dispose()
            {
                Frame.Dispose();
                Instances.Dispose();
                JointOffsets.Dispose();
                BlendOffsets.Dispose();
                MapOffsets.Dispose();
                Joints.Dispose();
                Blends.Dispose();
                Maps.Dispose();
                Results.Dispose();
            }
        }

        internal static void Tick()
        {
            var watch = Stopwatch.GetTimestamp();
            s_Ready.Clear();
            ulong signature = 1469598103934665603UL;
            for (int i = 0; i < s_Faces.Count; i++)
            {
                var face = s_Faces[i];
                try
                {
                    if (face == null || !face.Prepare()) continue;
                    face.PushControls();
                }
                catch (Exception e)
                {
                    UnityEngine.Debug.LogException(e, face);
                    face.enabled = false; // removes it; do not repeat the error every frame
                    i--;
                    continue;
                }
                s_Ready.Add(face);
                signature = unchecked((signature ^ face.Instance.id) * 1099511628211UL);
                signature = unchecked((signature ^ (ulong)face.applyMode) * 1099511628211UL);
            }
            if (s_Ready.Count == 0) return;
            if (signature != s_Signature)
            {
                Rebuild();
                s_Signature = signature;
            }

            var handle = AgesFacerigLibrary.Handle;
            using (var batch = new Batch(s_Ready, Allocator.TempJob))
            {
                var job = new EvaluateJob { Frame = batch.Pointer }.Schedule(s_Ready.Count, 4);
                if (s_Transforms.isCreated && s_Transforms.length > 0)
                    job = new TransformJob
                    {
                        Deltas = batch.Joints,
                        Source = s_Source,
                        Position = s_Position,
                        Rotation = s_Rotation,
                        Scale = s_Scale,
                    }.Schedule(s_Transforms, job);
                handle.AddDependency(job);
                handle.Complete();
                batch.ApplyWeights(s_Ready);
            }
            LastMilliseconds = (Stopwatch.GetTimestamp() - watch) * 1000.0 / Stopwatch.Frequency;
        }

        static void Rebuild()
        {
            Dispose();
            var transforms = new List<Transform>();
            var source = new List<int>();
            var bases = new List<AgesFaceRig.JointBinding>();
            int offset = 0;
            foreach (var face in s_Ready)
            {
                var pose = face.BasePose;
                for (int j = 0; j < pose.Length; j++)
                {
                    if (pose[j].target == null) continue;
                    transforms.Add(pose[j].target);
                    source.Add(offset + j);
                    bases.Add(pose[j]);
                }
                offset += (int)face.Info.joint_count;
            }
            s_Transforms = new TransformAccessArray(transforms.ToArray());
            s_Source = new NativeArray<int>(source.ToArray(), Allocator.Persistent);
            s_Position = new NativeArray<float3>(bases.Count, Allocator.Persistent);
            s_Rotation = new NativeArray<quaternion>(bases.Count, Allocator.Persistent);
            s_Scale = new NativeArray<float3>(bases.Count, Allocator.Persistent);
            for (int i = 0; i < bases.Count; i++)
            {
                s_Position[i] = bases[i].position;
                s_Rotation[i] = bases[i].rotation;
                s_Scale[i] = bases[i].scale;
            }
        }

        internal static void Dispose()
        {
            if (s_Transforms.isCreated) s_Transforms.Dispose();
            if (s_Source.IsCreated) s_Source.Dispose();
            if (s_Position.IsCreated) s_Position.Dispose();
            if (s_Rotation.IsCreated) s_Rotation.Dispose();
            if (s_Scale.IsCreated) s_Scale.Dispose();
            s_Signature = 0;
        }

        /// <summary>
        /// Evaluates one face now on the main thread and applies it (edit-mode preview,
        /// tests). False without a cooked rig. End a preview with RestoreBindPose.
        /// </summary>
        public static bool EvaluateImmediate(AgesFaceRig face)
        {
            if (face == null || !face.Prepare()) return false;
            face.PushControls();
            var one = new List<AgesFaceRig> { face };
            var handle = AgesFacerigLibrary.Handle;
            handle.Complete();
            using (var batch = new Batch(one, Allocator.TempJob))
            {
                handle.Api.evaluate_range(handle.Context, batch.Pointer, 0, 1, 0);
                if (batch.Results[0] < 0) return false;
                var pose = face.BasePose;
                for (int j = 0; j < pose.Length; j++)
                {
                    var b = pose[j];
                    if (b.target == null) continue;
                    var d = batch.Joints[j];
                    b.target.localPosition = b.position + new Vector3(d.pos.x, d.pos.y, d.pos.z);
                    b.target.localRotation = b.rotation * new Quaternion(d.rot.x, d.rot.y, d.rot.z, d.rot.w);
                    b.target.localScale = b.scale + new Vector3(d.scale.x, d.scale.y, d.scale.z);
                }
                batch.ApplyWeights(one);
            }
            return true;
        }
    }
}
