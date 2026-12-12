// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Motion
{
    [BurstCompile]
    public unsafe struct AgesPoseWarpingJob : IJobParallelFor
    {
        [NativeDisableUnsafePtrRestriction] public AgesPoseWarpFrame* Frame;
        public int Items, Batches;

        public void Execute(int batch)
        {
            AgesRange.Slice(Items, Batches, batch, out uint begin, out uint end);
            ref var slot = ref AgesMotionLibrary.Slot.Data;
            slot.api.pose_warp_range(slot.ctx, Frame, begin, end, (uint)batch);
        }
    }

    public sealed unsafe class AgesPoseWarpingStage : IAgesStage, IDisposable
    {
        public int Order => AgesStageOrder.PoseWarping;

        readonly List<AgesPoseWarping> _items = new List<AgesPoseWarping>();
        readonly List<AgesPoseWarping> _scheduled = new List<AgesPoseWarping>();
        NativeArray<AgesPoseWarper> _instances;
        NativeArray<AgesPoseWarpInput> _inputs;
        NativeArray<uint> _poseOffsets;
        NativeArray<AgesTransform> _rootMotion;
        AgesPoseWarpFrame* _frame;
        int _count;

        public void Add(AgesPoseWarping c)
        {
            if (!_items.Contains(c)) _items.Add(c);
        }

        public void Remove(AgesPoseWarping c) => _items.Remove(c);

        public void Prepare(AgesFrame frame)
        {
            _count = 0;
            _scheduled.Clear();
            if (_items.Count == 0) return;
            if (_frame == null)
                _frame = (AgesPoseWarpFrame*)UnsafeUtility.Malloc(sizeof(AgesPoseWarpFrame), 16, Allocator.Persistent);
            AgesCore.Reserve(ref _instances, _items.Count);
            AgesCore.Reserve(ref _inputs, _items.Count);
            AgesCore.Reserve(ref _poseOffsets, _items.Count);
            AgesCore.Reserve(ref _rootMotion, _items.Count);
            foreach (var c in _items)
            {
                var character = c.Character;
                if (character == null || character.World != frame.World || character.PoseOffset < 0 || c.Instance.id == 0) continue;
                var root = character.Root;
                Vector3 floor = root.InverseTransformDirection(c.floorNormal);
                float dt = c.LastDeltaTime;
                _instances[_count] = c.Instance;
                _poseOffsets[_count] = (uint)character.PoseOffset;
                _rootMotion[_count] = AgesPose.Make(c.LastDeltaPosition, c.LastDeltaRotation, Vector3.one);
                _inputs[_count] = new AgesPoseWarpInput
                {
                    locomotion_velocity = Vector(root.InverseTransformVector(c.locomotionVelocity)),
                    orientation_angle = c.orientationAngle * Mathf.Deg2Rad,
                    root_motion_velocity = Vector(dt > 0f ? c.LastDeltaPosition / dt : Vector3.zero),
                    stride_scale = c.strideScale,
                    floor_normal = Vector(floor),
                    weight = c.weight,
                    mode = c.mode == AgesPoseWarpMode.Manual
                        ? AgesMotionH.AGES_POSE_WARP_MODE_MANUAL
                        : AgesMotionH.AGES_POSE_WARP_MODE_GRAPH,
                };
                _scheduled.Add(c);
                _count++;
            }
        }

        static AgesVec3 Vector(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };

        public JobHandle Schedule(AgesFrame frame, JobHandle dependsOn)
        {
            if (_count == 0) return dependsOn;
            *_frame = new AgesPoseWarpFrame
            {
                size = (uint)sizeof(AgesPoseWarpFrame),
                version = AgesMotionH.AGES_POSE_WARP_FRAME_VERSION,
                dt = frame.DeltaTime,
                instances = (AgesPoseWarper*)_instances.GetUnsafePtr(),
                instance_count = (ulong)_count,
                inputs = (AgesPoseWarpInput*)_inputs.GetUnsafePtr(),
                poses = frame.PosePointer,
                pose_offsets = (uint*)_poseOffsets.GetUnsafePtr(),
                root_motion = (AgesTransform*)_rootMotion.GetUnsafePtr(),
            };
            int batches = AgesRange.Batches(_count);
            var job = new AgesPoseWarpingJob { Frame = _frame, Items = _count, Batches = batches }.Schedule(batches, 1, dependsOn);
            AgesMotionLibrary.Handle.AddDependency(job);
            return job;
        }

        public void Completed(AgesFrame frame)
        {
            for (int i = 0; i < _scheduled.Count; i++)
            {
                var c = _scheduled[i];
                c.CorrectedDeltaPosition = AgesPose.Position(_rootMotion[i]);
                c.CorrectedDeltaRotation = AgesPose.Rotation(_rootMotion[i]);
                c.HasCorrection = true;
            }
        }

        public void Dispose()
        {
            if (_instances.IsCreated) _instances.Dispose();
            if (_inputs.IsCreated) _inputs.Dispose();
            if (_poseOffsets.IsCreated) _poseOffsets.Dispose();
            if (_rootMotion.IsCreated) _rootMotion.Dispose();
            if (_frame != null) UnsafeUtility.Free(_frame, Allocator.Persistent);
            _frame = null;
        }
    }
}
