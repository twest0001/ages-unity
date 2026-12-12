// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Burst jobs over the library's RANGE entry points. Results don't depend on the
// scheduling: commit_setup and invalidation_end merge in id order.
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Jobs.LowLevel.Unsafe;
using Unity.Mathematics;

namespace Ages.Shadows
{
    [BurstCompile(CompileSynchronously = true)]
    unsafe struct VsmSetupLightsJob : IJobParallelFor
    {
        public int Count, BatchSize;
        [NativeDisableParallelForRestriction] public NativeArray<int> Status; // [0]: first error
#pragma warning disable CS0649 // set by the job system
        [NativeSetThreadIndex] int _thread;
#pragma warning restore CS0649

        public void Execute(int batch)
        {
            ref var slot = ref VsmShared.Slot.Data;
            int r = slot.api.setup_lights_range(slot.ctx, (uint)(batch * BatchSize), (uint)math.min(Count, (batch + 1) * BatchSize), (uint)_thread);
            if (r < 0) Status[0] = r;
        }
    }

    [BurstCompile(CompileSynchronously = true)]
    unsafe struct VsmInvalidationJob : IJobParallelFor
    {
        public int Phase, Count, BatchSize, ItemsPerEvent;
        [NativeDisableParallelForRestriction] public NativeArray<AgesVsmInvalidationItem> Scratch; // batch slices
        [NativeDisableParallelForRestriction] public NativeArray<int> Status;
#pragma warning disable CS0649 // set by the job system
        [NativeSetThreadIndex] int _thread;
#pragma warning restore CS0649

        public void Execute(int batch)
        {
            ref var slot = ref VsmShared.Slot.Data;
            int begin = batch * BatchSize, end = math.min(Count, (batch + 1) * BatchSize);
            var items = new AgesView
            {
                data = (AgesVsmInvalidationItem*)Scratch.GetUnsafePtr() + begin * ItemsPerEvent,
                count = (ulong)((end - begin) * ItemsPerEvent),
                stride = (uint)sizeof(AgesVsmInvalidationItem),
            };
            uint written;
            int r = slot.api.invalidation_range(slot.ctx, Phase, (uint)begin, (uint)end, (uint)_thread, &items, &written);
            if (r < 0) Status[0] = r;
        }
    }
}
