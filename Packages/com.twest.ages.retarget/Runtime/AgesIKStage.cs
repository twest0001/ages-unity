// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;

namespace Ages.Retarget
{
    [BurstCompile]
    public unsafe struct AgesIKJob : IJobParallelFor
    {
        [NativeDisableUnsafePtrRestriction] public AgesIkFrame* Frame;
        public int Items, Batches;

        public void Execute(int batch)
        {
            AgesRange.Slice(Items, Batches, batch, out uint begin, out uint end);
            ref var slot = ref AgesRetargetLibrary.Slot.Data;
            slot.api.ik_solve_range(slot.ctx, Frame, begin, end, (uint)batch);
        }
    }

    public sealed unsafe class AgesIKStage : IAgesStage, IDisposable
    {
        public int Order => AgesStageOrder.IK;

        readonly List<AgesIK> _items = new List<AgesIK>();
        NativeArray<AgesIkInstance> _instances;
        NativeArray<uint> _poseOffsets, _goalOffsets, _goalCounts;
        NativeArray<AgesTransform> _worldFromModel;
        NativeList<AgesIkGoal> _goals;
        AgesIkFrame* _frame;
        int _count;

        public void Add(AgesIK c)
        {
            if (!_items.Contains(c)) _items.Add(c);
        }

        public void Remove(AgesIK c) => _items.Remove(c);

        public void Prepare(AgesFrame frame)
        {
            _count = 0;
            if (_items.Count == 0) return;
            if (_frame == null)
            {
                _goals = new NativeList<AgesIkGoal>(Allocator.Persistent);
                _frame = (AgesIkFrame*)UnsafeUtility.Malloc(sizeof(AgesIkFrame), 16, Allocator.Persistent);
            }
            AgesCore.Reserve(ref _instances, _items.Count);
            AgesCore.Reserve(ref _poseOffsets, _items.Count);
            AgesCore.Reserve(ref _goalOffsets, _items.Count);
            AgesCore.Reserve(ref _goalCounts, _items.Count);
            AgesCore.Reserve(ref _worldFromModel, _items.Count);
            _goals.Clear();
            foreach (var c in _items)
            {
                var character = c.Character;
                if (character == null || character.World != frame.World || character.PoseOffset < 0) continue;
                int at = _goals.Length;
                int n = c.CollectGoals(_goals);
                if (n == 0) continue;
                _instances[_count] = c.Instance;
                _poseOffsets[_count] = (uint)character.PoseOffset;
                _goalOffsets[_count] = (uint)at;
                _goalCounts[_count] = (uint)n;
                var root = character.Root;
                _worldFromModel[_count] = AgesPose.Make(root.position, root.rotation, root.lossyScale);
                _count++;
            }
        }

        public JobHandle Schedule(AgesFrame frame, JobHandle dependsOn)
        {
            if (_count == 0) return dependsOn;
            *_frame = new AgesIkFrame
            {
                size = (uint)sizeof(AgesIkFrame),
                version = AgesRetargetH.AGES_IK_FRAME_VERSION,
                flags = AgesRetargetH.AGES_IK_FRAME_POSE_LOCAL,
                instances = (AgesIkInstance*)_instances.GetUnsafePtr(),
                instance_count = (ulong)_count,
                poses = frame.PosePointer,
                pose_offsets = (uint*)_poseOffsets.GetUnsafePtr(),
                goals = _goals.GetUnsafePtr(),
                goal_offsets = (uint*)_goalOffsets.GetUnsafePtr(),
                goal_counts = (uint*)_goalCounts.GetUnsafePtr(),
                world_from_model = (AgesTransform*)_worldFromModel.GetUnsafePtr(),
            };
            int batches = AgesRange.Batches(_count);
            var job = new AgesIKJob { Frame = _frame, Items = _count, Batches = batches }.Schedule(batches, 1, dependsOn);
            AgesRetargetLibrary.Handle.AddDependency(job);
            return job;
        }

        public void Completed(AgesFrame frame) { }

        public void Dispose()
        {
            if (_instances.IsCreated) _instances.Dispose();
            if (_poseOffsets.IsCreated) _poseOffsets.Dispose();
            if (_goalOffsets.IsCreated) _goalOffsets.Dispose();
            if (_goalCounts.IsCreated) _goalCounts.Dispose();
            if (_worldFromModel.IsCreated) _worldFromModel.Dispose();
            if (_goals.IsCreated) _goals.Dispose();
            if (_frame != null) UnsafeUtility.Free(_frame, Allocator.Persistent);
            _frame = null;
        }
    }
}
