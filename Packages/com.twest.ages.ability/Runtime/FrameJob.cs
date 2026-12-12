// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;
using Unity.Collections;
using Unity.Jobs;
using Unity.Mathematics;

namespace Ages.Ability
{
    /// <summary>frame_advance_range over every actor slot, in batches.</summary>
    [BurstCompile(CompileSynchronously = true)]
    public unsafe struct AbilityFrameJob : IJobParallelFor
    {
        public const int BatchSize = 64;
        public AgesAbWorld World;
        public int Count;
        /// <summary>[0]: first error; [1]: 1 if the job ran as Burst code.</summary>
        [NativeDisableParallelForRestriction] public NativeArray<int> Status;

        public static int Batches(int count) => (count + BatchSize - 1) / BatchSize;

        public void Execute(int batch)
        {
            ref var slot = ref AbilitySlots.Api.Data;
            uint begin = (uint)(batch * BatchSize);
            uint end = (uint)math.min(Count, (batch + 1) * BatchSize);
            int r = slot.api.frame_advance_range(slot.ctx, World, begin, end, 0);
            if (r < 0) Status[0] = r;
            if (batch == 0)
            {
                int burst = 1;
                NotBurst(ref burst);
                Status[1] = burst;
            }
        }

        [BurstDiscard]
        static void NotBurst(ref int burst) => burst = 0;
    }
}
