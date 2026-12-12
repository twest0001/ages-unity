// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Mathematics;

namespace Ages.Retarget
{
    /// <summary>One source skeleton's LOCAL pose as the MODEL pose the processor reads (scale baked into positions).</summary>
    [BurstCompile]
    public struct AgesModelPoseJob : IJobParallelFor
    {
        [ReadOnly] public NativeArray<int> SourceOffsets, ModelOffsets, Parents, Counts;
        [ReadOnly] public NativeArray<AgesTransform> Local;
        [NativeDisableParallelForRestriction] public NativeArray<AgesTransform> Model;
        [NativeDisableParallelForRestriction] public NativeArray<float3> Scales;

        public void Execute(int i)
        {
            int from = SourceOffsets[i], to = ModelOffsets[i];
            // Bone 0 is the model space itself.
            Model[to] = AgesPose.Identity;
            Scales[to] = 1f;
            for (int b = 1; b < Counts[i]; b++)
            {
                int parent = to + Parents[to + b];
                var local = Local[from + b];
                var p = Model[parent];
                quaternion parentRotation = AgesPose.Rotation(p);
                float3 position = AgesPose.Position(p) + math.rotate(parentRotation, AgesPose.Position(local) * Scales[parent]);
                quaternion rotation = math.normalize(math.mul(parentRotation, AgesPose.Rotation(local)));
                Model[to + b] = AgesPose.Make(position, rotation, new float3(1f));
                Scales[to + b] = Scales[parent] * AgesPose.Scale(local);
            }
        }
    }

    [BurstCompile]
    public unsafe struct AgesRetargetJob : IJobParallelFor
    {
        [NativeDisableUnsafePtrRestriction] public AgesRetargetFrame* Frame;
        public int Items, Batches;

        public void Execute(int batch)
        {
            AgesRange.Slice(Items, Batches, batch, out uint begin, out uint end);
            ref var slot = ref AgesRetargetLibrary.Slot.Data;
            slot.api.retarget_run_range(slot.ctx, Frame, begin, end, (uint)batch);
        }
    }

    public sealed unsafe class AgesRetargetStage : IAgesStage, IDisposable
    {
        public int Order => AgesStageOrder.Retarget;

        readonly List<AgesRetargetRuntime> _items = new List<AgesRetargetRuntime>();
        NativeArray<AgesRetargetInstance> _instances;
        NativeArray<int> _sourceOffsets, _modelOffsets, _counts, _parents;
        NativeArray<uint> _modelOffsetsU, _targetOffsets;
        NativeArray<AgesTransform> _model;
        NativeArray<float3> _scales;
        AgesRetargetFrame* _frame;
        int _count;

        public void Add(AgesRetargetRuntime c)
        {
            if (!_items.Contains(c)) _items.Add(c);
        }

        public void Remove(AgesRetargetRuntime c) => _items.Remove(c);

        /// <summary>The instance handle changed (history reset); picked up at the next Prepare.</summary>
        public void Refresh(AgesRetargetRuntime c) => Add(c);

        public void Prepare(AgesFrame frame)
        {
            _count = 0;
            if (_items.Count == 0) return;
            if (_frame == null) _frame = (AgesRetargetFrame*)UnsafeUtility.Malloc(sizeof(AgesRetargetFrame), 16, Allocator.Persistent);
            int total = 0;
            foreach (var c in _items)
                if (Ready(c, frame.World)) total += c.source.skeleton.BoneCount;
            AgesCore.Reserve(ref _instances, _items.Count);
            AgesCore.Reserve(ref _sourceOffsets, _items.Count);
            AgesCore.Reserve(ref _modelOffsets, _items.Count);
            AgesCore.Reserve(ref _modelOffsetsU, _items.Count);
            AgesCore.Reserve(ref _targetOffsets, _items.Count);
            AgesCore.Reserve(ref _counts, _items.Count);
            AgesCore.Reserve(ref _parents, total);
            AgesCore.Reserve(ref _model, total);
            AgesCore.Reserve(ref _scales, total);

            int at = 0;
            foreach (var c in _items)
            {
                if (!Ready(c, frame.World)) continue;
                var skeleton = c.source.skeleton;
                int n = skeleton.BoneCount;
                _instances[_count] = c.Instance;
                _sourceOffsets[_count] = c.source.PoseOffset;
                _modelOffsets[_count] = at;
                _modelOffsetsU[_count] = (uint)at;
                _targetOffsets[_count] = (uint)c.PoseOffset;
                _counts[_count] = n;
                for (int b = 0; b < n; b++) _parents[at + b] = math.max(0, skeleton.parents[b]);
                at += n;
                _count++;
            }
        }

        static bool Ready(AgesRetargetRuntime c, AgesAnimationWorld world) =>
            c.Instance.id != 0 && c.PoseOffset >= 0 && c.source != null && c.source.World == world && c.source.PoseOffset >= 0
            && c.source.skeleton.BoneCount == c.retargeter.sourceRig.skeleton.BoneCount;

        public JobHandle Schedule(AgesFrame frame, JobHandle dependsOn)
        {
            if (_count == 0) return dependsOn;
            // Pointers first: GetUnsafePtr throws once a scheduled job writes the array.
            *_frame = new AgesRetargetFrame
            {
                size = (uint)sizeof(AgesRetargetFrame),
                version = AgesRetargetH.AGES_RETARGET_FRAME_VERSION,
                dt = frame.DeltaTime,
                flags = AgesRetargetH.AGES_RETARGET_FRAME_OUT_LOCAL,
                instances = (AgesRetargetInstance*)_instances.GetUnsafePtr(),
                instance_count = (ulong)_count,
                source_poses = (AgesTransform*)_model.GetUnsafePtr(),
                source_offsets = (uint*)_modelOffsetsU.GetUnsafePtr(),
                target_poses = frame.PosePointer,
                target_offsets = (uint*)_targetOffsets.GetUnsafePtr(),
            };
            var model = new AgesModelPoseJob
            {
                SourceOffsets = _sourceOffsets, ModelOffsets = _modelOffsets, Parents = _parents, Counts = _counts,
                Local = frame.Poses, Model = _model, Scales = _scales,
            }.Schedule(_count, 1, dependsOn);
            int batches = AgesRange.Batches(_count);
            var job = new AgesRetargetJob { Frame = _frame, Items = _count, Batches = batches }.Schedule(batches, 1, model);
            AgesRetargetLibrary.Handle.AddDependency(job);
            return job;
        }

        public void Completed(AgesFrame frame) { }

        public void Dispose()
        {
            if (_instances.IsCreated) _instances.Dispose();
            if (_sourceOffsets.IsCreated) _sourceOffsets.Dispose();
            if (_modelOffsets.IsCreated) _modelOffsets.Dispose();
            if (_modelOffsetsU.IsCreated) _modelOffsetsU.Dispose();
            if (_targetOffsets.IsCreated) _targetOffsets.Dispose();
            if (_counts.IsCreated) _counts.Dispose();
            if (_parents.IsCreated) _parents.Dispose();
            if (_model.IsCreated) _model.Dispose();
            if (_scales.IsCreated) _scales.Dispose();
            if (_frame != null) UnsafeUtility.Free(_frame, Allocator.Persistent);
            _frame = null;
        }
    }
}
