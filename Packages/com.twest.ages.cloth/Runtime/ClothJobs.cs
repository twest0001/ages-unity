// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Runtime.InteropServices;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Mathematics;
using UnityEngine.Jobs;

namespace Ages.Cloth
{
    /// <summary>Vertex stream 0 of a render copy: deform_range writes straight into it.</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct ClothVertex
    {
        public float3 position;
        public float3 normal;
        public float4 tangent;
    }

    /// <summary>Reads every bone's and component's matrix off the main thread.</summary>
    [BurstCompile(CompileSynchronously = true)]
    struct ClothGatherJob : IJobParallelForTransform
    {
        /// <summary>Per transform: the body it is the component transform of, or -1.</summary>
        [ReadOnly] public NativeArray<int> ComponentOf;
        [WriteOnly] public NativeArray<float4x4> LocalToWorld;
        [NativeDisableParallelForRestriction] public NativeArray<float4x4> WorldToComponent;

        public void Execute(int index, TransformAccess transform)
        {
            if (!transform.isValid)
            {
                LocalToWorld[index] = float4x4.identity;
                return;
            }
            LocalToWorld[index] = transform.localToWorldMatrix;
            int body = ComponentOf[index];
            if (body >= 0) WorldToComponent[body] = transform.worldToLocalMatrix;
        }
    }

    static class ClothMath
    {
        public static AgesTransform Decompose(float4x4 m)
        {
            float3 x = m.c0.xyz, y = m.c1.xyz, z = m.c2.xyz;
            float3 s = new float3(math.length(x), math.length(y), math.length(z));
            if (math.dot(math.cross(x, y), z) < 0) s.x = -s.x;
            quaternion q = quaternion.LookRotationSafe(
                s.z != 0 ? z / s.z : new float3(0, 0, 1),
                s.y != 0 ? y / s.y : new float3(0, 1, 0));
            return new AgesTransform
            {
                rot = new AgesQuat { x = q.value.x, y = q.value.y, z = q.value.z, w = q.value.w },
                pos = new AgesVec3 { x = m.c3.x, y = m.c3.y, z = m.c3.z },
                scale = new AgesVec3 { x = s.x, y = s.y, z = s.z },
            };
        }
    }

    /// <summary>Component-space bone transforms: componentWorldToLocal * boneLocalToWorld.</summary>
    [BurstCompile(CompileSynchronously = true)]
    struct ClothBoneJob : IJobParallelFor
    {
        [ReadOnly] public NativeArray<int2> Bones; // x = body, y = transform index
        [ReadOnly] public NativeArray<float4x4> LocalToWorld;
        [ReadOnly] public NativeArray<float4x4> WorldToComponent;
        [WriteOnly] public NativeArray<AgesTransform> Result;

        public void Execute(int i)
        {
            var b = Bones[i];
            Result[i] = ClothMath.Decompose(math.mul(WorldToComponent[b.x], LocalToWorld[b.y]));
        }
    }

    /// <summary>Each item's component_to_world, with the uniform scale the solver wants.</summary>
    [BurstCompile(CompileSynchronously = true)]
    unsafe struct ClothItemJob : IJobParallelFor
    {
        [ReadOnly] public NativeArray<int> ComponentIndex; // per item: its component transform
        [ReadOnly] public NativeArray<float4x4> LocalToWorld;
        [NativeDisableParallelForRestriction] public NativeArray<AgesClothStepItem> Items;

        public void Execute(int i)
        {
            var t = ClothMath.Decompose(LocalToWorld[ComponentIndex[i]]);
            float s = math.cmax(math.abs(new float3(t.scale.x, t.scale.y, t.scale.z)));
            t.scale = new AgesVec3 { x = s, y = s, z = s };
            var item = (AgesClothStepItem*)Items.GetUnsafePtr() + i;
            item->component_to_world = t;
        }
    }

    /// <summary>step_range over one item per job index (each instance is independent).</summary>
    [BurstCompile(CompileSynchronously = true)]
    unsafe struct ClothStepJob : IJobParallelFor
    {
        [NativeDisableUnsafePtrRestriction] public AgesClothStepFrame* Frame;
        [NativeDisableParallelForRestriction] public NativeArray<int> Status;
        /// <summary>The items to step, by index into the frame (sleeping cloths are left out).</summary>
        [ReadOnly] public NativeArray<int> Run;
        [NativeSetThreadIndex] int _thread;

        public void Execute(int k)
        {
            int i = Run[k];
            ref var slot = ref ClothShared.Slot.Data;
            int r = slot.api.step_range(slot.ctx, Frame, (uint)i, (uint)i + 1, (uint)_thread);
            if (r < 0) Status[0] = r;
        }
    }

    [BurstCompile(CompileSynchronously = true)]
    unsafe struct ClothDeformJob : IJobParallelFor
    {
        [NativeDisableUnsafePtrRestriction] public AgesClothDeformFrame* Frame;
        /// <summary>One result per item: a cloth that fails keeps its last shape alone.</summary>
        [NativeDisableParallelForRestriction] public NativeArray<int> Status;
        [ReadOnly] public NativeArray<int> Run;
        [NativeSetThreadIndex] int _thread;

        public void Execute(int k)
        {
            int i = Run[k];
            ref var slot = ref ClothShared.Slot.Data;
            Status[i] = slot.api.deform_range(slot.ctx, Frame, (uint)i, (uint)i + 1, (uint)_thread);
        }
    }
}
