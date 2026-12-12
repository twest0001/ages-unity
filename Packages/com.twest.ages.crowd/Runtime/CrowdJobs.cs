// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Mathematics;

namespace Ages.Crowd
{
    public enum CrowdPhase { Lod, Follow, Steer, Move }

    /// <summary>One RANGE phase of the frame over every agent slot.</summary>
    [BurstCompile(CompileSynchronously = true)]
    public unsafe struct CrowdPhaseJob : IJobParallelFor
    {
        public AgesCrowdWorld World;
        public CrowdPhase Phase;
        public int SlotCount;
        public int BatchSize;
        [NativeDisableParallelForRestriction] public NativeArray<int> Status; // [0]: first error

        public static int Batches(int count, int batchSize) => (count + batchSize - 1) / batchSize;

        public void Execute(int batch)
        {
            ref var s = ref CrowdShared.Slot.Data;
            uint begin = (uint)(batch * BatchSize);
            uint end = (uint)math.min(SlotCount, (batch + 1) * BatchSize);
            int r;
            switch (Phase)
            {
                case CrowdPhase.Lod: r = s.api.lod_range(s.ctx, World, begin, end); break;
                case CrowdPhase.Follow: r = s.api.follow_range(s.ctx, World, begin, end); break;
                case CrowdPhase.Steer: r = s.api.steer_range(s.ctx, World, begin, end); break;
                default: r = s.api.move_range(s.ctx, World, begin, end); break;
            }
            if (r < 0) Status[0] = r;
        }
    }

    /// <summary>Poses and per-slot info, written straight into native arrays.</summary>
    [BurstCompile(CompileSynchronously = true)]
    public unsafe struct CrowdPoseJob : IJobParallelFor
    {
        public AgesCrowdWorld World;
        public int SlotCount;
        public int BatchSize;
        [NativeDisableParallelForRestriction] public NativeArray<AgesTransform> Transforms;
        [NativeDisableParallelForRestriction] public NativeArray<AgesCrowdSlotInfo> Infos;
        [NativeDisableParallelForRestriction] public NativeArray<int> Status;

        public void Execute(int batch)
        {
            ref var s = ref CrowdShared.Slot.Data;
            uint begin = (uint)(batch * BatchSize);
            uint end = (uint)math.min(SlotCount, (batch + 1) * BatchSize);
            var transforms = new AgesView { data = Transforms.GetUnsafePtr(), count = (ulong)Transforms.Length, stride = (uint)sizeof(AgesTransform) };
            var infos = new AgesView { data = Infos.GetUnsafePtr(), count = (ulong)Infos.Length, stride = (uint)sizeof(AgesCrowdSlotInfo) };
            int r = s.api.write_poses_range(s.ctx, World, begin, end, &transforms, &infos);
            if (r < 0) Status[0] = r;
        }
    }
}
