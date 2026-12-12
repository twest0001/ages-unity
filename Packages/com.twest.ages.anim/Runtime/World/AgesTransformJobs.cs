// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;
using Unity.Collections;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Jobs;

namespace Ages.Anim
{
    /// <summary>LOCAL TRS of the listed transforms into the pose buffer.</summary>
    [BurstCompile]
    public struct AgesGatherJob : IJobParallelForTransform
    {
        [ReadOnly] public NativeArray<int> PoseIndex;
        [NativeDisableParallelForRestriction] public NativeArray<AgesTransform> Poses;

        public void Execute(int index, [ReadOnly] TransformAccess transform)
        {
            if (!transform.isValid) return;
            transform.GetLocalPositionAndRotation(out Vector3 p, out Quaternion r);
            Poses[PoseIndex[index]] = AgesPose.Make(p, r, transform.localScale);
        }
    }

    /// <summary>The pose buffer back onto the transforms.</summary>
    [BurstCompile]
    public struct AgesScatterJob : IJobParallelForTransform
    {
        [ReadOnly] public NativeArray<int> PoseIndex;
        [ReadOnly] public NativeArray<AgesTransform> Poses;

        public void Execute(int index, TransformAccess transform)
        {
            if (!transform.isValid) return;
            var t = Poses[PoseIndex[index]];
            float4 q = new float4(t.rot.x, t.rot.y, t.rot.z, t.rot.w);
            if (math.lengthsq(q) < 0.5f) return; // nothing was written for this character yet
            transform.SetLocalPositionAndRotation(AgesPose.Position(t), AgesPose.Rotation(t));
            transform.localScale = AgesPose.Scale(t);
        }
    }
}
