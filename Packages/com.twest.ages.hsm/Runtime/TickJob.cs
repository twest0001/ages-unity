// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Mathematics;

namespace Ages.Hsm
{
    /// <summary>
    /// tick_range over batches of instances. Batch b writes its commands from
    /// element b * BatchSize * MaxCommands, so concatenating the batches in order
    /// gives the same stream as one call over every instance.
    /// </summary>
    [BurstCompile(CompileSynchronously = true)]
    public unsafe struct HsmTickJob : IJobParallelFor
    {
        public const int MaxCommands = (int)AgesHsmH.AGES_HSM_MAX_CMDS_PER_TICK;

        public float DeltaTime;
        public int Count;
        public int BatchSize;
        [NativeDisableParallelForRestriction] public NativeArray<AgesHsmCmd> Commands;
        [NativeDisableParallelForRestriction] public NativeArray<uint> CommandCounts;
        /// <summary>[0]: first error; [1]: 1 if the job ran as Burst code.</summary>
        [NativeDisableParallelForRestriction] public NativeArray<int> Status;

        public void Execute(int batch)
        {
            ref var slot = ref HsmShared.Slot.Data;
            int begin = batch * BatchSize;
            int end = math.min(Count, begin + BatchSize);
            var view = new AgesView
            {
                data = (AgesHsmCmd*)Commands.GetUnsafePtr() + begin * MaxCommands,
                count = (ulong)((end - begin) * MaxCommands),
                stride = (uint)sizeof(AgesHsmCmd),
            };
            uint written = 0;
            int r = slot.api.tick_range(slot.ctx, DeltaTime, (uint)begin, (uint)end, &view, &written);
            CommandCounts[batch] = r < 0 ? 0 : written;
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
