// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;

namespace Ages.Motion
{
    [BurstCompile]
    public unsafe struct AgesMotionMatchingJob : IJobParallelFor
    {
        [NativeDisableUnsafePtrRestriction] public AgesMmFrame* Frame;
        public int Items, Batches;

        public void Execute(int batch)
        {
            AgesRange.Slice(Items, Batches, batch, out uint begin, out uint end);
            ref var slot = ref AgesMotionLibrary.Slot.Data;
            slot.api.mm_update_range(slot.ctx, Frame, begin, end, (uint)batch);
        }
    }

    public sealed unsafe class AgesMotionMatchingStage : IAgesStage, IDisposable
    {
        const int MaxEvents = 8;
        public int Order => AgesStageOrder.MotionMatching;

        readonly List<AgesMotionMatcher> _items = new List<AgesMotionMatcher>();
        NativeArray<AgesMmCharacter> _instances;
        NativeArray<AgesMmInput> _inputs;
        NativeArray<uint> _poseOffsets, _curveOffsets, _eventCounts;
        NativeArray<int> _trajectoryOffsets;
        NativeArray<AgesTransform> _rootMotion;
        NativeArray<AgesMmResult> _results;
        NativeArray<float> _curves;
        NativeArray<AgesAnimEvent> _events;
        NativeList<AgesTrajectorySample> _trajectories;
        AgesMmFrame* _frame;
        int _count;

        public void Add(AgesMotionMatcher c)
        {
            if (!_items.Contains(c)) _items.Add(c);
        }

        public void Remove(AgesMotionMatcher c) => _items.Remove(c);

        public void Prepare(AgesFrame frame)
        {
            _count = 0;
            if (_items.Count == 0) return;
            if (_frame == null)
            {
                _frame = (AgesMmFrame*)UnsafeUtility.Malloc(sizeof(AgesMmFrame), 16, Allocator.Persistent);
                _trajectories = new NativeList<AgesTrajectorySample>(Allocator.Persistent);
            }
            int n = _items.Count, curves = 0;
            foreach (var c in _items) curves += c.CurveCount;
            AgesCore.Reserve(ref _instances, n);
            AgesCore.Reserve(ref _inputs, n);
            AgesCore.Reserve(ref _poseOffsets, n);
            AgesCore.Reserve(ref _curveOffsets, n);
            AgesCore.Reserve(ref _eventCounts, n);
            AgesCore.Reserve(ref _trajectoryOffsets, n);
            AgesCore.Reserve(ref _rootMotion, n);
            AgesCore.Reserve(ref _results, n);
            AgesCore.Reserve(ref _curves, Math.Max(1, curves));
            AgesCore.Reserve(ref _events, n * MaxEvents);
            _trajectories.Clear();

            int curveAt = 0;
            foreach (var c in _items)
            {
                c.StageIndex = -1;
                if (c.World != frame.World || c.PoseOffset < 0 || c.Instance.id == 0) continue;
                int first = _trajectories.Length;
                uint flags = c.BuildTrajectory(frame.DeltaTime, _trajectories);
                var root = c.Root;
                _instances[_count] = c.Instance;
                _poseOffsets[_count] = (uint)c.PoseOffset;
                _curveOffsets[_count] = (uint)curveAt;
                _eventCounts[_count] = 0;
                _trajectoryOffsets[_count] = first;
                _inputs[_count] = new AgesMmInput
                {
                    world_from_model = AgesPose.Make(root.position, root.rotation, root.lossyScale),
                    trajectory_count = (uint)(_trajectories.Length - first),
                    flags = flags,
                    play_rate_multiplier = 1f,
                };
                curveAt += c.CurveCount;
                c.StageIndex = _count++;
            }
            // The list is complete, so its address no longer moves.
            for (int i = 0; i < _count; i++)
            {
                var input = _inputs[i];
                input.trajectory = _trajectories.GetUnsafePtr() + _trajectoryOffsets[i];
                _inputs[i] = input;
            }
        }

        public JobHandle Schedule(AgesFrame frame, JobHandle dependsOn)
        {
            if (_count == 0) return dependsOn;
            *_frame = new AgesMmFrame
            {
                size = (uint)sizeof(AgesMmFrame),
                version = AgesMotionH.AGES_MM_FRAME_VERSION,
                dt = frame.DeltaTime,
                instances = (AgesMmCharacter*)_instances.GetUnsafePtr(),
                instance_count = (ulong)_count,
                inputs = (AgesMmInput*)_inputs.GetUnsafePtr(),
                poses = frame.PosePointer,
                pose_offsets = (uint*)_poseOffsets.GetUnsafePtr(),
                root_motion = (AgesTransform*)_rootMotion.GetUnsafePtr(),
                curves = (float*)_curves.GetUnsafePtr(),
                curve_offsets = (uint*)_curveOffsets.GetUnsafePtr(),
                results = (AgesMmResult*)_results.GetUnsafePtr(),
                events = (AgesAnimEvent*)_events.GetUnsafePtr(),
                event_counts = (uint*)_eventCounts.GetUnsafePtr(),
                max_events = MaxEvents,
            };
            int batches = AgesRange.Batches(_count);
            var job = new AgesMotionMatchingJob { Frame = _frame, Items = _count, Batches = batches }.Schedule(batches, 1, dependsOn);
            AgesMotionLibrary.Handle.AddDependency(job);
            return job;
        }

        public void Completed(AgesFrame frame)
        {
            // Event handlers may add or remove characters, so walk a snapshot by index.
            for (int i = _items.Count - 1; i >= 0; i--)
            {
                if (i >= _items.Count) continue;
                var c = _items[i];
                int at = c.StageIndex;
                if (at < 0 || at >= _count) continue;
                c.ReadResults(_results[at], _rootMotion[at], _curves, (int)_curveOffsets[at], _events, at * MaxEvents,
                    (int)Math.Min(_eventCounts[at], MaxEvents));
            }
        }

        public void Dispose()
        {
            if (_instances.IsCreated) _instances.Dispose();
            if (_inputs.IsCreated) _inputs.Dispose();
            if (_poseOffsets.IsCreated) _poseOffsets.Dispose();
            if (_curveOffsets.IsCreated) _curveOffsets.Dispose();
            if (_eventCounts.IsCreated) _eventCounts.Dispose();
            if (_trajectoryOffsets.IsCreated) _trajectoryOffsets.Dispose();
            if (_rootMotion.IsCreated) _rootMotion.Dispose();
            if (_results.IsCreated) _results.Dispose();
            if (_curves.IsCreated) _curves.Dispose();
            if (_events.IsCreated) _events.Dispose();
            if (_trajectories.IsCreated) _trajectories.Dispose();
            if (_frame != null) UnsafeUtility.Free(_frame, Allocator.Persistent);
            _frame = null;
        }
    }
}
