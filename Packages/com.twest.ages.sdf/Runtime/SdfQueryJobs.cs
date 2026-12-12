// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Mathematics;

namespace Ages.Sdf
{
    // query_distance and query_rays are RANGE calls: each job index is a disjoint slice.

    [BurstCompile]
    unsafe struct SdfDistanceJob : IJobParallelFor
    {
        public const int Slice = 64;
        public AgesSdfScene scene;
        public float maxDistance;
        [ReadOnly] public NativeArray<float3> points;
        [NativeDisableParallelForRestriction, WriteOnly] public NativeArray<AgesSdfDistanceResult> results;

        public static int Slices(int count) => (count + Slice - 1) / Slice;

        public void Execute(int index)
        {
            ref var slot = ref SdfShared.Slot.Data;
            int first = index * Slice;
            int count = math.min(Slice, points.Length - first);
            slot.api.query_distance(slot.ctx, scene, (AgesVec3*)points.GetUnsafeReadOnlyPtr(), maxDistance,
                (AgesSdfDistanceResult*)results.GetUnsafePtr(), (uint)first, (uint)count);
        }
    }

    [BurstCompile]
    unsafe struct SdfRayJob : IJobParallelFor
    {
        public const int Slice = 32;
        public AgesSdfScene scene;
        [ReadOnly] public NativeArray<AgesSdfRay> rays;
        [NativeDisableParallelForRestriction, WriteOnly] public NativeArray<AgesSdfRayHit> hits;

        public static int Slices(int count) => (count + Slice - 1) / Slice;

        public void Execute(int index)
        {
            ref var slot = ref SdfShared.Slot.Data;
            int first = index * Slice;
            int count = math.min(Slice, rays.Length - first);
            slot.api.query_rays(slot.ctx, scene, (AgesSdfRay*)rays.GetUnsafeReadOnlyPtr(),
                (AgesSdfRayHit*)hits.GetUnsafePtr(), (uint)first, (uint)count);
        }
    }
}
