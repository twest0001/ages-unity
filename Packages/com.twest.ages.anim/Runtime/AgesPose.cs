// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Runtime.CompilerServices;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Mathematics;
using UnityEngine;

namespace Ages.Anim
{
    /// <summary>ages_transform &lt;-&gt; Unity maths. Unity's conventions are the host's, so nothing is converted.</summary>
    public static class AgesPose
    {
        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public static AgesTransform Make(float3 position, quaternion rotation, float3 scale)
        {
            AgesTransform t = default;
            t.rot = UnsafeUtility.As<quaternion, AgesQuat>(ref rotation);
            t.pos = UnsafeUtility.As<float3, AgesVec3>(ref position);
            t.scale = UnsafeUtility.As<float3, AgesVec3>(ref scale);
            return t;
        }

        public static AgesTransform Identity => Make(float3.zero, quaternion.identity, new float3(1f));
        public static AgesTransform Make(Transform t) => Make(t.localPosition, t.localRotation, t.localScale);

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public static float3 Position(in AgesTransform t) => new float3(t.pos.x, t.pos.y, t.pos.z);
        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public static quaternion Rotation(in AgesTransform t) => new quaternion(t.rot.x, t.rot.y, t.rot.z, t.rot.w);
        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public static float3 Scale(in AgesTransform t) => new float3(t.scale.x, t.scale.y, t.scale.z);

        public static AgesVec3 Vec(float3 v) => UnsafeUtility.As<float3, AgesVec3>(ref v);
        public static AgesQuat Quat(quaternion q) => UnsafeUtility.As<quaternion, AgesQuat>(ref q);
        public static float3 Float3(AgesVec3 v) => new float3(v.x, v.y, v.z);
        public static quaternion Quaternion(AgesQuat q) => new quaternion(q.x, q.y, q.z, q.w);
    }
}
