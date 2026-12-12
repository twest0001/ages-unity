// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Mathematics;

namespace Ages.Vehicles
{
    /// <summary>wheel_queries_range over batches of step slots. RANGE.</summary>
    [BurstCompile(CompileSynchronously = true)]
    unsafe struct VehicleQueriesJob : IJobParallelFor
    {
        public AgesVehicleWorld World;
        public int SlotCount;
        public int SlotsPerJob;
        [NativeDisableParallelForRestriction] public NativeArray<AgesVehicleWheelQuery> Queries;
        [NativeDisableParallelForRestriction] public NativeArray<int> Status;

        public void Execute(int batch)
        {
            ref var slot = ref VehicleShared.Slot.Data;
            uint begin = (uint)(batch * SlotsPerJob);
            uint end = (uint)math.min(SlotCount, (batch + 1) * SlotsPerJob);
            var view = new AgesView { data = Queries.GetUnsafePtr(), count = (ulong)Queries.Length, stride = (uint)sizeof(AgesVehicleWheelQuery) };
            int r = slot.api.wheel_queries_range(slot.ctx, World, begin, end, &view);
            if (r < 0) Status[0] = r;
        }
    }

    /// <summary>simulate_range over batches of step slots. RANGE.</summary>
    [BurstCompile(CompileSynchronously = true)]
    unsafe struct VehicleSimulateJob : IJobParallelFor
    {
        public AgesVehicleWorld World;
        public int SlotCount;
        public int SlotsPerJob;
        [ReadOnly] public NativeArray<AgesVehicleWheelHit> Hits;
        [NativeDisableParallelForRestriction] public NativeArray<AgesVehicleBodyForce> Forces;
        [NativeDisableParallelForRestriction] public NativeArray<AgesVehicleWheelState> Wheels;
        [NativeDisableParallelForRestriction] public NativeArray<int> Status;

        public void Execute(int batch)
        {
            ref var slot = ref VehicleShared.Slot.Data;
            uint begin = (uint)(batch * SlotsPerJob);
            uint end = (uint)math.min(SlotCount, (batch + 1) * SlotsPerJob);
            var hits = new AgesCview { data = Hits.GetUnsafeReadOnlyPtr(), count = (ulong)Hits.Length, stride = (uint)sizeof(AgesVehicleWheelHit) };
            var forces = new AgesView { data = Forces.GetUnsafePtr(), count = (ulong)Forces.Length, stride = (uint)sizeof(AgesVehicleBodyForce) };
            var wheels = new AgesView { data = Wheels.GetUnsafePtr(), count = (ulong)Wheels.Length, stride = (uint)sizeof(AgesVehicleWheelState) };
            int r = slot.api.simulate_range(slot.ctx, World, begin, end, &hits, &forces, &wheels);
            if (r < 0) Status[0] = r;
        }
    }
}
