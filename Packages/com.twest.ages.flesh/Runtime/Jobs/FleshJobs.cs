// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;

namespace Ages.Flesh
{
    /// <summary>step_range over one item per job index; instances are independent.</summary>
    [BurstCompile(CompileSynchronously = true)]
    unsafe struct FleshStepJob : IJobParallelFor
    {
        [NativeDisableUnsafePtrRestriction] public AgesFleshStepFrame* Frame;
        [NativeDisableParallelForRestriction] public NativeArray<int> Status;

        public void Execute(int i)
        {
            ref var slot = ref FleshShared.Slot.Data;
            int r = slot.api.step_range(slot.ctx, Frame, (uint)i, (uint)i + 1);
            if (r < 0) Status[0] = r;
        }
    }

    [BurstCompile(CompileSynchronously = true)]
    unsafe struct FleshDeformJob : IJobParallelFor
    {
        [NativeDisableUnsafePtrRestriction] public AgesFleshDeformFrame* Frame;
        /// <summary>One result per item: a body that fails keeps its last shape.</summary>
        [WriteOnly] public NativeArray<int> Status;

        public void Execute(int i)
        {
            ref var slot = ref FleshShared.Slot.Data;
            Status[i] = slot.api.deform_range(slot.ctx, Frame, (uint)i, (uint)i + 1);
        }
    }
}
