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
    /// <summary>inertialize_range over a slice of the instances.</summary>
    [BurstCompile]
    public unsafe struct AgesInertializeJob : IJobParallelFor
    {
        [NativeDisableUnsafePtrRestriction] public AgesInertializeFrame* Frame;
        public int Items, Batches;

        public void Execute(int batch)
        {
            AgesRange.Slice(Items, Batches, batch, out uint begin, out uint end);
            ref var slot = ref AgesMotionLibrary.Slot.Data;
            slot.api.inertialize_range(slot.ctx, Frame, begin, end, (uint)batch);
        }
    }

    /// <summary>Last modifier of the frame: blends each requested pose switch.</summary>
    public sealed unsafe class AgesInertializationStage : IAgesStage, IDisposable
    {
        public int Order => AgesStageOrder.Inertialization;

        readonly List<AgesInertialization> _items = new List<AgesInertialization>();
        NativeArray<AgesInertializer> _instances;
        NativeArray<uint> _poseOffsets, _blending;
        NativeArray<AgesTransform> _worldFromModel;
        NativeList<AgesInertializeRequest> _requests;
        AgesInertializeFrame* _frame;
        int _count;

        public void Add(AgesInertialization c)
        {
            if (!_items.Contains(c)) _items.Add(c);
        }

        public void Remove(AgesInertialization c) => _items.Remove(c);

        public void Prepare(AgesFrame frame)
        {
            if (!_requests.IsCreated)
            {
                _requests = new NativeList<AgesInertializeRequest>(Allocator.Persistent);
                _frame = (AgesInertializeFrame*)UnsafeUtility.Malloc(sizeof(AgesInertializeFrame), 16, Allocator.Persistent);
            }
            _count = 0;
            if (_items.Count == 0) return;
            AgesCore.Reserve(ref _instances, _items.Count);
            AgesCore.Reserve(ref _poseOffsets, _items.Count);
            AgesCore.Reserve(ref _blending, _items.Count);
            AgesCore.Reserve(ref _worldFromModel, _items.Count);
            _requests.Clear();
            foreach (var c in _items)
            {
                var character = c.Character;
                c.StageIndex = -1;
                if (character == null || character.World != frame.World || character.PoseOffset < 0) continue;
                _instances[_count] = c.Instance;
                _poseOffsets[_count] = (uint)character.PoseOffset;
                var root = character.Root;
                _worldFromModel[_count] = AgesPose.Make(root.position, root.rotation, root.lossyScale);
                c.StageIndex = _count;
                c.TakeRequests(_requests);
                _count++;
            }
            if (_requests.Length == 0) return;
            var library = AgesMotionLibrary.Handle;
            library.Complete();
            int r = library.Api.inertialize_request(library.Context, _requests.GetUnsafePtr(), (uint)_requests.Length);
            if (r < 0) UnityEngine.Debug.LogWarning($"[ages] inertialize_request: {AgesCore.ResultName(r)}");
        }

        public JobHandle Schedule(AgesFrame frame, JobHandle dependsOn)
        {
            if (_count == 0) return dependsOn;
            *_frame = new AgesInertializeFrame
            {
                size = (uint)sizeof(AgesInertializeFrame),
                version = AgesMotionH.AGES_INERTIALIZE_FRAME_VERSION,
                dt = frame.DeltaTime,
                instances = (AgesInertializer*)_instances.GetUnsafePtr(),
                instance_count = (ulong)_count,
                poses = frame.PosePointer,
                pose_offsets = (uint*)_poseOffsets.GetUnsafePtr(),
                world_from_model = (AgesTransform*)_worldFromModel.GetUnsafePtr(),
                blending = (uint*)_blending.GetUnsafePtr(),
            };
            int batches = AgesRange.Batches(_count);
            var job = new AgesInertializeJob { Frame = _frame, Items = _count, Batches = batches }.Schedule(batches, 1, dependsOn);
            AgesMotionLibrary.Handle.AddDependency(job);
            return job;
        }

        public void Completed(AgesFrame frame)
        {
            foreach (var c in _items)
                if (c.StageIndex >= 0 && c.StageIndex < _count) c.IsBlending = _blending[c.StageIndex] != 0;
        }

        public void Dispose()
        {
            if (_instances.IsCreated) _instances.Dispose();
            if (_poseOffsets.IsCreated) _poseOffsets.Dispose();
            if (_blending.IsCreated) _blending.Dispose();
            if (_worldFromModel.IsCreated) _worldFromModel.Dispose();
            if (_requests.IsCreated)
            {
                _requests.Dispose();
                UnsafeUtility.Free(_frame, Allocator.Persistent);
                _frame = null;
            }
        }
    }
}
