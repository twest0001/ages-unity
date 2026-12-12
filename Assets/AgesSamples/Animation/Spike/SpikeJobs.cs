// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Jobs.LowLevel.Unsafe;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Animations;
using UnityEngine.Jobs;

namespace Ages.Samples.AnimSpike
{
    static unsafe class SpikePose
    {
        public static void Set(AgesTransform* t, float3 p, quaternion r, float3 s)
        {
            t->rot = UnsafeUtility.As<quaternion, AgesQuat>(ref r);
            t->pos = UnsafeUtility.As<float3, AgesVec3>(ref p);
            t->scale = UnsafeUtility.As<float3, AgesVec3>(ref s);
            t->_pad0 = 0f;
            t->_pad1 = 0f;
        }

        public static quaternion Rot(in AgesTransform t) => new quaternion(t.rot.x, t.rot.y, t.rot.z, t.rot.w);
        public static float3 Pos(in AgesTransform t) => new float3(t.pos.x, t.pos.y, t.pos.z);
        public static float3 Scale(in AgesTransform t) => new float3(t.scale.x, t.scale.y, t.scale.z);

        [BurstDiscard]
        public static void ClearIfManaged(ref int burst) => burst = 0;
    }

    /// <summary>
    /// Mode A per character: inside the animation graph, read the stream into the
    /// shared pose array, call process_range(i, i+1), write the stream back.
    /// </summary>
    [BurstCompile(CompileSynchronously = true)]
    public unsafe struct SpikeAnimationJob : IAnimationJob
    {
        [ReadOnly] public NativeArray<TransformStreamHandle> Handles;
        [NativeDisableUnsafePtrRestriction] public SpikeFrame* Frame;
        [NativeDisableUnsafePtrRestriction] public int* BurstFlag;
        public int Character;
        public byte CallNative;

        public void ProcessRootMotion(AnimationStream stream) { }

        public void ProcessAnimation(AnimationStream stream)
        {
            int bones = (int)Frame->boneCount;
            AgesTransform* src = Frame->src + Character * bones;
            AgesTransform* dst = Frame->dst + Character * bones;
            for (int b = 0; b < bones; b++)
            {
                var h = Handles[b];
                SpikePose.Set(src + b, h.GetLocalPosition(stream), h.GetLocalRotation(stream), h.GetLocalScale(stream));
            }
            if (CallNative != 0)
            {
                ref var slot = ref SpikeNative.Slot.Data;
                slot.api.processRange(slot.ctx, Frame, (uint)Character, (uint)Character + 1, (uint)JobsUtility.ThreadIndex);
            }
            else
            {
                UnsafeUtility.MemCpy(dst, src, bones * sizeof(AgesTransform));
            }
            for (int b = 0; b < bones; b++)
            {
                var h = Handles[b];
                h.SetLocalPosition(stream, SpikePose.Pos(dst[b]));
                h.SetLocalRotation(stream, SpikePose.Rot(dst[b]));
                h.SetLocalScale(stream, SpikePose.Scale(dst[b]));
            }
            if (Character == 0)
            {
                int burst = 1;
                SpikePose.ClearIfManaged(ref burst);
                *BurstFlag = burst;
            }
        }
    }

    [BurstCompile(CompileSynchronously = true)]
    public unsafe struct SpikeGatherJob : IJobParallelForTransform
    {
        [NativeDisableUnsafePtrRestriction] public AgesTransform* Poses;

        public void Execute(int index, [ReadOnly] TransformAccess transform)
        {
            transform.GetLocalPositionAndRotation(out Vector3 p, out Quaternion r);
            SpikePose.Set(Poses + index, p, r, transform.localScale);
        }
    }

    [BurstCompile(CompileSynchronously = true)]
    public unsafe struct SpikeScatterJob : IJobParallelForTransform
    {
        [NativeDisableUnsafePtrRestriction] public AgesTransform* Poses;

        public void Execute(int index, TransformAccess transform)
        {
            transform.SetLocalPositionAndRotation(SpikePose.Pos(Poses[index]), SpikePose.Rot(Poses[index]));
            transform.localScale = SpikePose.Scale(Poses[index]);
        }
    }

    /// <summary>One batch of characters through a RANGE entry (process or sample).</summary>
    [BurstCompile(CompileSynchronously = true)]
    public unsafe struct SpikeRangeJob : IJobParallelFor
    {
        [NativeDisableUnsafePtrRestriction] public SpikeFrame* Frame;
        public int BatchSize;
        public byte Sample;

        public void Execute(int batch)
        {
            ref var slot = ref SpikeNative.Slot.Data;
            uint begin = (uint)(batch * BatchSize);
            uint end = math.min(Frame->characterCount, begin + (uint)BatchSize);
            uint worker = (uint)JobsUtility.ThreadIndex;
            if (Sample != 0) slot.api.sampleRange(slot.ctx, Frame, begin, end, worker);
            else slot.api.processRange(slot.ctx, Frame, begin, end, worker);
        }
    }
}
