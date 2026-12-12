// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Mathematics;

namespace Ages.SmartObjects
{
    /// <summary>
    /// A batch of queries through query_range. Query i writes up to Capacity
    /// results at element i * Capacity, and its count at Counts[i].
    /// </summary>
    [BurstCompile(CompileSynchronously = true)]
    public unsafe struct SobjQueryJob : IJobParallelFor
    {
        public AgesSobjWorld World;
        public int Count;
        public int BatchSize;
        public int Capacity;
        [ReadOnly] public NativeArray<AgesSobjQuery> Queries;
        [NativeDisableParallelForRestriction] public NativeArray<AgesSobjQueryResult> Results;
        [NativeDisableParallelForRestriction] public NativeArray<uint> Counts;
        /// <summary>[0]: first error; [1]: 1 if the job ran as Burst code.</summary>
        [NativeDisableParallelForRestriction] public NativeArray<int> Status;

        public static int Batches(int count, int batchSize) => (count + batchSize - 1) / batchSize;

        public void Execute(int batch)
        {
            ref var slot = ref SobjShared.Slot.Data;
            uint begin = (uint)(batch * BatchSize);
            uint end = (uint)math.min(Count, (batch + 1) * BatchSize);
            var queries = new AgesCview { data = Queries.GetUnsafeReadOnlyPtr(), count = (ulong)Count, stride = (uint)sizeof(AgesSobjQuery) };
            var results = new AgesView { data = Results.GetUnsafePtr(), count = (ulong)Results.Length, stride = (uint)sizeof(AgesSobjQueryResult) };
            var counts = new AgesView { data = Counts.GetUnsafePtr(), count = (ulong)Counts.Length, stride = sizeof(uint) };
            int r = slot.api.query_range(slot.ctx, World, &queries, begin, end, (uint)Capacity, &results, &counts);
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
